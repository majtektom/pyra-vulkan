// Materiał z przemieszczeniem i teselacją (Material::displacementHeight): siatka dzielona na GPU na drobne trójkąty,
// nowe wierzchołki przesunięte wzdłuż normalnej o wysokość z mapy (shared/object/displacement.slang). Piksele zapisuje ten sam
// shadeGBuffer co zwykłe siatki (gbuffer_common.slang) - tekstury, mapa normalnych, warstwy materiału, oświetlenie
// deferred bez zmian; inna jest tylko geometria. Cienie: displacement_shadow (ta sama teselacja i przemieszczenie).
// Ten sam shader robi samo wygładzanie (Material::tessellationSmoothing, wysokość 0): teselacja Phonga zaokrągla
// kanciastą siatkę (modele MD2), bez mapy wysokości.
// Parametry z pakietu materiału: materialDisplacement() (wysokość, poziom środka), materialTessellation() (piksele
// krawędzi, maks. podział); mapa wysokości = material().heightTextureSet (jak paralaksa).

import gbuffer.gbuffer_common;
import shared.object.displacement;
import shared.material.material_data;
import shared.material.material_sampling;
import shared.math.normal_matrix;
import shared.frame.globals;
import shared.material.gbuffer_output;
import shared.object.object_push;

struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float3 color : COLOR;
    [[vk::location(3)]] float2 texCoord : TEXCOORD0;
};

// Punkt kontrolny: już w świecie (podział krawędzi liczymy z odległości od kamery w świecie), UV po transformacji
// materiału (mapa wysokości i tekstury czytane w tych samych współrzędnych).
struct ControlPoint
{
    float3 worldPos : POSITION;
    float3 worldNormal : NORMAL;
    float3 color : COLOR;
    float2 texCoord : TEXCOORD0;
};

struct PatchConstants
{
    float EdgeTessFactor[3] : SV_TessFactor;
    float InsideTessFactor  : SV_InsideTessFactor;
};

// Shader wierzchołków: przekształcenie do świata (rzutowanie na ekran dopiero po przemieszczeniu, w domain).
ControlPoint vertexMain(VertexInput input)
{
    ControlPoint o;
    o.worldPos = mul(push.model, float4(input.position, 1.0)).xyz;
    o.worldNormal = normalize(mul(normalMatrix(push.model), input.normal));
    o.color = input.color;
    o.texCoord = materialUv(input.texCoord);
    return o;
}

// Bez teselacji (karta jej nie ma albo wyłączona): zwykła siatka jak w gbuffer.slang, bez reliefu.
VertexOutput vertexMainNoTess(VertexInput input)
{
    const float4 worldPos4 = mul(push.model, float4(input.position, 1.0));
    VertexOutput o;
    o.position = mul(proj, mul(view, worldPos4));
    o.worldPos = worldPos4.xyz;
    o.worldNormal = normalize(mul(normalMatrix(push.model), input.normal));
    o.color = input.color;
    o.texCoord = materialUv(input.texCoord);
    o.lodFade = 0.0;
    return o;
}

// Podział trójkąta (raz na trójkąt): każda krawędź osobno z displacementEdgeTess, wnętrze jak najgęstsza krawędź;
// trójkąt poza kadrem - 0 (odrzucony).
// Krawędź k leży naprzeciw wierzchołka k.
PatchConstants ConstantsHS(InputPatch<ControlPoint, 3> ip)
{
    const float2 tess = materialTessellation();
    const float2 disp = materialDisplacement();
    PatchConstants o;
    // Trójkąt poza kadrem kamery (z zapasem na relief) - podział 0 = teselator go pomija.
    if (displacementPatchOutside(mul(proj, view), ip[0].worldPos, ip[1].worldPos, ip[2].worldPos,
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
// Punkt kontrolny bez zmian (shader kadłuba wymagany przez potok teselacji).
ControlPoint hullMain(InputPatch<ControlPoint, 3> ip, uint i : SV_OutputControlPointID)
{
    return ip[i];
}

[domain("tri")]
// Nowy wierzchołek z teselatora: położenie, normalna, kolor i UV z wag barycentrycznych, potem przesunięcie wzdłuż
// normalnej o wysokość z mapy i rzut na ekran. Normalna zostaje z siatki - nachylenie reliefu daje mapa normalnych
// materiału (najlepiej policzona z tej samej mapy wysokości).
VertexOutput domainMain(PatchConstants pc, float3 bary : SV_DomainLocation, const OutputPatch<ControlPoint, 3> patch)
{
    // Gładka powierzchnia z rzadkiej siatki (teselacja Phonga), potem relief wzdłuż normalnej.
    const float3 worldPos = phongTessellation(bary, patch[0].worldPos, patch[1].worldPos, patch[2].worldPos,
                                              patch[0].worldNormal, patch[1].worldNormal, patch[2].worldNormal);
    const float3 normal = normalize(patch[0].worldNormal * bary.x + patch[1].worldNormal * bary.y + patch[2].worldNormal * bary.z);
    const float2 uv = patch[0].texCoord * bary.x + patch[1].texCoord * bary.y + patch[2].texCoord * bary.z;
    const float4 factors = float4(pc.EdgeTessFactor[0], pc.EdgeTessFactor[1], pc.EdgeTessFactor[2], pc.InsideTessFactor);
    const float2 disp = materialDisplacement();
    const float3 displaced = displacedVertex(worldPos, normal, material().heightTextureSet, bary, patch[0].texCoord,
                                             patch[1].texCoord, patch[2].texCoord, uv, factors, disp.x, disp.y);

    VertexOutput o;
    o.position = mul(proj, mul(view, float4(displaced, 1.0)));
    o.worldPos = displaced;
    o.worldNormal = normal;
    o.color = patch[0].color * bary.x + patch[1].color * bary.y + patch[2].color * bary.z;
    o.texCoord = uv;
    o.lodFade = 0.0;
    return o;
}

// Piksel: zapis G-Buffera jak zwykła siatka.
GBufferOutput fragmentMain(VertexOutput input, bool frontFace : SV_IsFrontFace)
{
    return shadeGBuffer(input, frontFace, true);
}
