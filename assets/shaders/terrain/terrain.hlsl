
#include "shared/globals.hlsl"   // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)

#include "shared/terrain_height.hlsl"
#include "shared/gbuffer_output.hlsl"   // teren zapisuje G-Buffer - oświetlenie, cienie i mgłę liczy deferred

#include "shared/material_push.hlsl"   // blok push constants (układ jak w push_constants.h)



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

// UWAGA: tylko część 3x3 macierzy modelu (bez odwracania) - poprawne przy skali równej we wszystkich osiach.
float3x3 inverseTranspose3x3(float4x4 m)
{
    float3x3 a = float3x3(m[0].xyz, m[1].xyz, m[2].xyz);
    return a;
}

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
    float4 worldPos4 = mul(model, float4(input.position, 1.0));
    VertexOutput output;
    output.position = mul(proj, mul(view, worldPos4));
    output.worldPos = worldPos4.xyz;
    output.worldNormal = normalize(mul(inverseTranspose3x3(model), input.normal));
    output.color = input.color;
    output.texCoord = input.texCoord;
    output.matColor = baseColorFactor;
    output.localPosXZ = input.position.xz;
    return output;
}

// Na ile kawałków podzielić trójkąt (raz na trójkąt): współczynnik każdej krawędzi z terrainEdgeTess.
HS_CONSTANT_DATA_OUTPUT ConstantsHS(InputPatch<HS_INPUT, 3> ip, uint PatchID : SV_PrimitiveID)
{
    HS_CONSTANT_DATA_OUTPUT output;
    // Podział każdej krawędzi zależy tylko od niej samej (długość, odległość jej środka od kamery) - sąsiednie węzły o różnym
    // LOD dzielą wspólną krawędź identycznie, więc na granicy nie ma szczelin. (Dawniej jeden współczynnik na cały węzeł,
    // zależny od jego LOD: wspólna krawędź była z jednej strony pocięta na 4 kawałki podniesione do terenu, z drugiej na 1-2.)
    // Krawędź k leży naprzeciw wierzchołka k.
    if (heightmapEnabled == 0)
    {
        output.EdgeTessFactor[0] = tessellationFactor;
        output.EdgeTessFactor[1] = tessellationFactor;
        output.EdgeTessFactor[2] = tessellationFactor;
        output.InsideTessFactor  = tessellationFactor;
        return output;
    }
    output.EdgeTessFactor[0] = terrainEdgeTess(ip[1].position, ip[2].position, model, textures[heightmapTextureSet], layerWorldSize, tessellationFactor, tessellationDistance);
    output.EdgeTessFactor[1] = terrainEdgeTess(ip[2].position, ip[0].position, model, textures[heightmapTextureSet], layerWorldSize, tessellationFactor, tessellationDistance);
    output.EdgeTessFactor[2] = terrainEdgeTess(ip[0].position, ip[1].position, model, textures[heightmapTextureSet], layerWorldSize, tessellationFactor, tessellationDistance);
    output.InsideTessFactor  = max(output.EdgeTessFactor[0], max(output.EdgeTessFactor[1], output.EdgeTessFactor[2]));
    return output;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("ConstantsHS")]
// Punkt kontrolny bez zmian (shader kadłuba wymagany przez potok teselacji).
HS_OUTPUT hullMain(InputPatch<HS_INPUT, 3> ip, uint i : SV_OutputControlPointID, uint PatchID : SV_PrimitiveID)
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
    if (heightmapEnabled != 0)
    {
        // Wysokość: wspólna funkcja z shaderem map cieni terenu (shared/terrain_height.hlsl).
        position.y = terrainHeightAt(textures[heightmapTextureSet], globalSampler, position.xz, layerWorldSize, scaleY);
        normal = terrainNormalAt(textures[heightmapTextureSet], globalSampler, position.xz, layerWorldSize, scaleY);
    }
    
    float4 worldPos4 = mul(model, float4(position, 1.0));
    
    output.position = mul(proj, mul(view, worldPos4));
    output.worldPos = worldPos4.xyz;
    output.worldNormal = normalize(mul(inverseTranspose3x3(model), normal));
    output.color = color;
    output.texCoord = texCoord;
    output.matColor = baseColorFactor;
    output.localPosXZ = position.xz;
    
    return output;
}

/**
 * @brief Próbkuje maskę splat-mapy (wagę warstwy) na podstawie spakowanej tablicy.
 */
float sampleTerrainMask(uint index, float2 worldUV)
{
    uint group = index / 4u; // Grupa w tablicy uint4
    uint lane = index % 4u;  // Indeks składowej (x, y, z lub w)
    if (group == 0u) return textures[layerMaskTextureSets[0][lane]].Sample(globalSampler, worldUV).r;
    if (group == 1u) return textures[layerMaskTextureSets[1][lane]].Sample(globalSampler, worldUV).r;
    return textures[layerMaskTextureSets[2][lane]].Sample(globalSampler, worldUV).r;
}

/**
 * @brief Pobiera indeks tekstury tekstury fizycznej z tablicy bindless.
 */
uint sampleTerrainTextureSet(uint index)
{
    uint group = index / 4u;
    uint lane = index % 4u;
    if (group == 0u) return layerBaseTextureSets[0][lane];
    if (group == 1u) return layerBaseTextureSets[1][lane];
    return layerBaseTextureSets[2][lane];
}

/**
 * @brief Próbkuje kolor konkretnej warstwy terenu.
 */
float3 sampleTerrainLayer(uint index, float2 uv)
{
    return textures[sampleTerrainTextureSet(index)].Sample(globalSampler, uv).rgb;
}

/**
 * @brief Shader pikseli terenu: mieszanie warstw (splatting) i zapis powierzchni do G-Buffera.
 *
 * Oświetlenia tu nie ma - teren trafia do G-Buffera jak każdy inny obiekt nieprzezroczysty, a światła, cienie,
 * mgłę i mgłę wojny liczy raz przebieg deferred (shared/surface_lighting.hlsl).
 */
GBufferOutput fragmentMain(VertexOutput input)
{
    // Domyślny kolor pobierany z głównej tekstury dyfuzyjnej
    float4 baseColor = textures[baseColorTextureSet].Sample(globalSampler, input.texCoord) * float4(input.color, 1.0) * baseColorFactor;

    // KROK 1: MIESZANIE WIELU WARSTW TEKSTUR (Texture Splatting)
    if (layerBlendEnabled != 0 && layerCount > 0)
    {
        float worldSize = max(layerWorldSize, 0.0001);
        // Współrzędne UV dla maski są rozciągnięte na całą wielkość terenu [0.0, 1.0]
        float2 maskWorldUV = input.localPosXZ / worldSize;
        
        // Zaczynamy od warstwy podstawowej (tło terenu np. trawa pod spodem)
        float3 blended = sampleTerrainLayer(0u, input.texCoord);

        uint blendLayerCount = min(layerCount, 12u);
        // Iteracyjne nakładanie kolejnych warstw na podstawie masek wagowych (Splat Maps)
        for (uint i = 1u; i < blendLayerCount; ++i)
        {
            float maskVal = saturate(sampleTerrainMask(i, maskWorldUV));
            if (maskVal > 0.001)
            {
                float3 layerColor = sampleTerrainLayer(i, input.texCoord);
                blended = lerp(blended, layerColor, maskVal); // Liniowe mieszanie (blendowanie)
            }
        }
        baseColor.rgb = blended;
    }

    if (baseColor.a < alphaMaskCutoff)
        discard;

    SurfaceData surf;
    surf.albedo = baseColor.rgb;
    surf.alpha = 1.0;
    float3 metallicRoughness = textures[physicalDescriptorTextureSet].Sample(globalSampler, input.texCoord).bga;
    surf.metallic = metallicRoughness.x * metallicFactor;
    surf.roughness = metallicRoughness.y * roughnessFactor;
    surf.ao = textures[occlusionTextureSet].Sample(globalSampler, input.texCoord).r;
    surf.emissive = textures[emissiveTextureSet].Sample(globalSampler, input.texCoord).rgb;
    surf.normal = perturbNormal(normalize(input.worldNormal), input.worldPos, input.texCoord,
                                textures[normalTextureSet].Sample(globalSampler, input.texCoord).xyz, bumpIntensity);
    surf.worldPos = input.worldPos;
    return packGBuffer(surf);
}
