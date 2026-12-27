import shared.frame.globals;   // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)

import shared.object.terrain_height;
import shared.material.gbuffer_output;   // teren zapisuje G-Buffer - oświetlenie, cienie i mgłę liczy deferred

import shared.object.object_push;   // push constants obiektu + rekord materiału (push_constants.h)
import shared.material.material_sampling;   // materialEmission, applyMaterialLayers (parametry Material)
import shared.math.normal_matrix;   // normalMatrix - macierz normalnych (poprawna też przy nierównej skali)
import shared.material.material_data;
import shared.material.surface;
import shared.frame.bindless;



struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float3 color : COLOR;
    [[vk::location(3)]] float2 texCoord : TEXCOORD0;
};

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float3 color : COLOR;
    [[vk::location(1)]] float2 texCoord : TEXCOORD0;
    [[vk::location(2)]] float4 matColor : TEXCOORD1;
    [[vk::location(3)]] float3 worldPos : TEXCOORD2;
    [[vk::location(4)]] float3 worldNormal : TEXCOORD3;
    [[vk::location(5)]] float2 localPosXZ : TEXCOORD4; // Współrzędne lokalne X i Z (potrzebne do wyznaczenia UV dla masek)
};

struct HS_INPUT
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float3 color : COLOR;
    float2 texCoord : TEXCOORD0;
};

struct HS_CONSTANT_DATA_OUTPUT
{
    float EdgeTessFactor[3]  : SV_TessFactor;
    float InsideTessFactor   : SV_InsideTessFactor;
};

struct HS_OUTPUT
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float3 color : COLOR;
    float2 texCoord : TEXCOORD0;
};

// Teselacja: shader wierzchołków tylko przekazuje punkty kontrolne - wysokość z mapy doda shader domeny.
HS_INPUT vertexMain(VertexInput input)
{
    HS_INPUT output;
    output.position = input.position;
    output.normal = input.normal;
    output.color = input.color;
    output.texCoord = input.texCoord;
    return output;
}

// Wariant bez teselacji: zwykłe przekształcenie wierzchołka siatki terenu (wysokość już w siatce z CPU).
VertexOutput vertexMainNoTess(VertexInput input)
{
    float4 worldPos4 = mul(push.model, float4(input.position, 1.0));
    VertexOutput output;
    output.position = mul(proj, mul(view, worldPos4));
    output.worldPos = worldPos4.xyz;
    output.worldNormal = normalize(mul(normalMatrix(push.model), input.normal));
    output.color = input.color;
    output.texCoord = input.texCoord;
    output.matColor = material().baseColorFactor;
    output.localPosXZ = input.position.xz;
    return output;
}

// Na ile kawałków podzielić trójkąt (raz na trójkąt): współczynnik każdej krawędzi z terrainEdgeTess.
HS_CONSTANT_DATA_OUTPUT ConstantsHS(InputPatch<HS_INPUT, 3> ip)
{
    HS_CONSTANT_DATA_OUTPUT output;
    // Podział każdej krawędzi zależy tylko od niej samej (długość na ekranie z odległości jej środka) - sąsiednie węzły o różnym
    // LOD dzielą wspólną krawędź identycznie, więc na granicy nie ma szczelin. (Dawniej jeden współczynnik na cały węzeł,
    // zależny od jego LOD: wspólna krawędź była z jednej strony pocięta na 4 kawałki podniesione do terenu, z drugiej na 1-2.)
    // Krawędź k leży naprzeciw wierzchołka k.
    const MaterialData mat = material();   // parametry terenu z rekordu materiału (shared/material/material_data.slang)
    if (!terrainHeightmapEnabled(mat))
    {
        output.EdgeTessFactor[0] = mat.tessellationFactor;
        output.EdgeTessFactor[1] = mat.tessellationFactor;
        output.EdgeTessFactor[2] = mat.tessellationFactor;
        output.InsideTessFactor  = mat.tessellationFactor;
        return output;
    }
    output.EdgeTessFactor[0] = terrainEdgeTess(ip[1].position, ip[2].position, push.model, textures[mat.terrainHeightmapTextureSet], mat.layerWorldSize, mat.tessellationEdgePixels);
    output.EdgeTessFactor[1] = terrainEdgeTess(ip[2].position, ip[0].position, push.model, textures[mat.terrainHeightmapTextureSet], mat.layerWorldSize, mat.tessellationEdgePixels);
    output.EdgeTessFactor[2] = terrainEdgeTess(ip[0].position, ip[1].position, push.model, textures[mat.terrainHeightmapTextureSet], mat.layerWorldSize, mat.tessellationEdgePixels);
    output.InsideTessFactor  = max(output.EdgeTessFactor[0], max(output.EdgeTessFactor[1], output.EdgeTessFactor[2]));
    return output;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("ConstantsHS")]
// Punkt kontrolny bez zmian (shader kadłuba wymagany przez potok teselacji).
HS_OUTPUT hullMain(InputPatch<HS_INPUT, 3> ip, uint i : SV_OutputControlPointID)
{
    HS_OUTPUT output;
    output.position = ip[i].position;
    output.normal = ip[i].normal;
    output.color = ip[i].color;
    output.texCoord = ip[i].texCoord;
    return output;
}

[domain("tri")]
// Nowy wierzchołek z teselatora: położenie z wag barycentrycznych trójkąta, wysokość z mapy wysokości (wspólna funkcja
// z cieniami - terrainHeightAt), normalna z różnic wysokości (terrainNormalAt).
VertexOutput domainMain(HS_CONSTANT_DATA_OUTPUT input, float3 barycentricCoords : SV_DomainLocation, const OutputPatch<HS_OUTPUT, 3> patch)
{
    VertexOutput output;
    const MaterialData mat = material();   // rekord materiału raz (shared/material/material_data.slang)

    // Interpolacja wierzchołków za pomocą współrzędnych barycentrycznych
    float3 position = patch[0].position * barycentricCoords.x +
                      patch[1].position * barycentricCoords.y +
                      patch[2].position * barycentricCoords.z;
                      
    float3 normal = patch[0].normal * barycentricCoords.x +
                    patch[1].normal * barycentricCoords.y +
                    patch[2].normal * barycentricCoords.z;
                    
    float3 color = patch[0].color * barycentricCoords.x +
                   patch[1].color * barycentricCoords.y +
                   patch[2].color * barycentricCoords.z;
                   
    float2 texCoord = patch[0].texCoord * barycentricCoords.x +
                      patch[1].texCoord * barycentricCoords.y +
                      patch[2].texCoord * barycentricCoords.z;

    // Przemieszczenie na podstawie mapy wysokości (Heightmap displacement)
    if (terrainHeightmapEnabled(mat))
    {
        // Wysokość: wspólna funkcja z shaderem map cieni terenu (shared/object/terrain_height.slang).
        position.y = terrainHeightAt(textures[mat.terrainHeightmapTextureSet], globalSampler, position.xz, mat.layerWorldSize, mat.terrainScaleY);
        normal = terrainNormalAt(textures[mat.terrainHeightmapTextureSet], globalSampler, position.xz, mat.layerWorldSize, mat.terrainScaleY);
    }
    
    float4 worldPos4 = mul(push.model, float4(position, 1.0));
    
    output.position = mul(proj, mul(view, worldPos4));
    output.worldPos = worldPos4.xyz;
    output.worldNormal = normalize(mul(normalMatrix(push.model), normal));
    output.color = color;
    output.texCoord = texCoord;
    output.matColor = mat.baseColorFactor;
    output.localPosXZ = position.xz;
    
    return output;
}

/**
 * @brief Próbkuje maskę splat-mapy (wagę warstwy nr index) z rekordu materiału mat.
 */
float sampleTerrainMask(MaterialData mat, uint index, float2 worldUV)
{
    return textures[layerMaskTextureSet(mat, index)].Sample(globalSampler, worldUV).r;
}

/**
 * @brief Próbkuje kolor warstwy terenu nr index (tekstura z rekordu materiału mat).
 */
float3 sampleTerrainLayer(MaterialData mat, uint index, float2 uv)
{
    return textures[layerBaseTextureSet(mat, index)].Sample(globalSampler, uv).rgb;
}

/**
 * @brief Shader pikseli terenu: mieszanie warstw (splatting) i zapis powierzchni do G-Buffera.
 *
 * Oświetlenia tu nie ma - teren trafia do G-Buffera jak każdy inny obiekt nieprzezroczysty, a światła, cienie,
 * mgłę i mgłę wojny liczy raz przebieg deferred (shared/lighting/surface_lighting.slang).
 */
GBufferOutput fragmentMain(VertexOutput input)
{
    const MaterialData mat = material();   // rekord materiału raz (shared/material/material_data.slang)
    float4 baseColor;

    // KROK 1: MIESZANIE WIELU WARSTW TEKSTUR (Texture Splatting)
    if (terrainLayerCount(mat) > 0)
    {
        float worldSize = max(mat.layerWorldSize, 0.0001);
        // Współrzędne UV dla maski są rozciągnięte na całą wielkość terenu [0.0, 1.0]
        float2 maskWorldUV = input.localPosXZ / worldSize;
        
        // Zaczynamy od warstwy podstawowej (tło terenu np. trawa pod spodem)
        float3 blended = sampleTerrainLayer(mat, 0u, input.texCoord);

        uint blendLayerCount = min(terrainLayerCount(mat), 12u);
        // Iteracyjne nakładanie kolejnych warstw na podstawie masek wagowych (Splat Maps)
        for (uint i = 1u; i < blendLayerCount; ++i)
        {
            float maskVal = saturate(sampleTerrainMask(mat, i, maskWorldUV));
            if (maskVal > 0.001)
            {
                float3 layerColor = sampleTerrainLayer(mat, i, input.texCoord);
                blended = lerp(blended, layerColor, maskVal); // Liniowe mieszanie (blendowanie)
            }
        }
        baseColor = float4(blended, 1.0);   // teren z warstwami jest zawsze pełny - alfa warstw nic nie wycina
    }
    else
    {
        // Bez warstw: główna tekstura dyfuzyjna.
        baseColor = sampleOrSolid(mat.baseColorTextureSet, input.texCoord) * float4(input.color, 1.0) * mat.baseColorFactor;
    }

    if (baseColor.a < mat.alphaMaskCutoff)
        discard;

    SurfaceData surf = surfaceDefaults();
    surf.albedo = baseColor.rgb;
    surf.alpha = 1.0;
    float3 metallicRoughness = sampleOrSolid(mat.physicalDescriptorTextureSet, input.texCoord).bga;
    surf.metallic = metallicRoughness.x * mat.metallicFactor;
    surf.roughness = metallicRoughness.y * mat.roughnessFactor;
    surf.ao = sampleOrSolid(mat.occlusionTextureSet, input.texCoord).r;
    surf.emissive = materialEmission(sampleOrSolid(mat.emissiveTextureSet, input.texCoord).rgb);
    surf.normal = perturbNormal(normalize(input.worldNormal), input.worldPos, input.texCoord,
                                sampleOrSolid(mat.normalTextureSet, input.texCoord).xyz, mat.bumpIntensity);
    surf.worldPos = input.worldPos;
    // Lakier (np. mokry teren po deszczu) i emisja z Material. Transformacji UV teren nie bierze: jego UV to położenie
    // na mapie (maski warstw), a powtarzanie tekstur warstw ustala layerWorldSize (rekord materiału).
    applyMaterialLayers(surf);
    return packGBuffer(surf);
}
