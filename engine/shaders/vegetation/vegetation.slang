import shared.material.cutout;
import shared.lighting.surface_lighting;   // wspólne oświetlenie, cienie i atmosfera

import shared.frame.globals;   // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)

import shared.object.object_push;   // push constants obiektu + rekord materiału (push_constants.h)
import shared.material.material_sampling;   // materialUv, materialEmission, applyMaterialLayers (parametry Material)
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
};

// Kołysanie roślin na wietrze: przesunięcie sinusem zależnym od czasu i pozycji (sąsiednie rośliny nie w fazie),
// rosnące z wysokością wierzchołka - podstawa stoi w miejscu.
VertexOutput vertexMain(VertexInput input)
{
    float3 pos = input.position;

    float wind = sin(windTime * 2.5 + pos.x * 0.3 + pos.z * 0.3 + input.texCoord.y * 5.0) * windStrength;
    pos.x += wind * pos.y * 0.15;
    pos.z += wind * pos.y * 0.08;

    float4 worldPos4 = mul(push.model, float4(pos, 1.0));
    VertexOutput output;
    output.position = mul(proj, mul(view, worldPos4));
    output.worldPos = worldPos4.xyz;

    output.worldNormal = normalize(mul(normalMatrix(push.model), input.normal));
    output.color = input.color;
    output.texCoord = materialUv(input.texCoord);   // Material::uvScale/uvOffset/uvScrollSpeed
    output.matColor = material().baseColorFactor;
    return output;
}

// Roślina do G-Buffera: alpha-test liści, potem zwykła powierzchnia PBR.
float4 fragmentMain(VertexOutput input) : SV_Target0
{
    // Kolor bazowy (tekstura x kolor wierzchołka x kolor materiału); poniżej progu alfy - piksel odrzucony.
    float4 baseColor = textures[material().baseColorTextureSet].Sample(globalSampler, input.texCoord) * float4(input.color, 1.0) * input.matColor;
    if (cutoutAlpha(textures[material().baseColorTextureSet], globalSampler, input.texCoord, baseColor.a) < material().alphaMaskCutoff)
        discard;

    // Powierzchnia: glTF trzyma metaliczność (B) i chropowatość (G) w jednej teksturze.
    SurfaceData s = surfaceDefaults();
    s.albedo = baseColor.rgb;
    s.alpha = baseColor.a;
    float3 metallicRoughness = textures[material().physicalDescriptorTextureSet].Sample(globalSampler, input.texCoord).bga;
    s.metallic = metallicRoughness.x * material().metallicFactor;
    s.roughness = metallicRoughness.y * material().roughnessFactor;
    s.ao = textures[material().occlusionTextureSet].Sample(globalSampler, input.texCoord).r;
    s.emissive = materialEmission(textures[material().emissiveTextureSet].Sample(globalSampler, input.texCoord).rgb);
    s.normal = perturbNormal(normalize(input.worldNormal), input.worldPos, input.texCoord,
                             textures[material().normalTextureSet].Sample(globalSampler, input.texCoord).xyz, material().bumpIntensity);
    s.worldPos = input.worldPos;
    applyMaterialLayers(s);   // np. Material::subsurface - prześwitujące liście pod słońce

    // Oświetlenie (z cieniami) i atmosfera - te same funkcje co w przebiegu deferred.
    return float4(shadeSurfaceForward(s), s.alpha);
}
