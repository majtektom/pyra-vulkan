import gbuffer.gbuffer_common;
import shared.object.instancing;   // objectModel - macierz z push constants albo z bufora instancji
import shared.object.lod_fade;     // objectLodFade, lodFadeHides - płynne przejście poziomów szczegółów
import shared.object.impostor_cards;   // wybór prostokąta impostora zwróconego do kamery
import shared.object.impostor_texel;   // odczyt atlasu impostora bez filtrowania
import shared.material.material_data;
import shared.material.surface;
import shared.frame.bindless;
import shared.material.material_sampling;
import shared.math.normal_matrix;
import shared.frame.globals;
import shared.material.gbuffer_output;

struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float3 color : COLOR;
    [[vk::location(3)]] float2 texCoord : TEXCOORD0;
};

/**
 * @brief Vertex Shader dla statycznych obiektów geometrii w renderingu odroczonym (Deferred).
 * 
 * Transformuje wierzchołki statycznej siatki do przestrzeni projekcji ekranu 
 * oraz oblicza normalne i pozycje świata niezbędne do napełnienia G-Buffera.
 */
VertexOutput vertexMain(VertexInput input, uint instanceId : SV_InstanceID)
{
    const float4x4 model = objectModel(instanceId);
    float4 worldPos4 = mul(model, float4(input.position, 1.0));
    VertexOutput output;
    output.position = mul(proj, mul(view, worldPos4));
    output.worldPos = worldPos4.xyz;
    output.worldNormal = normalize(mul(normalMatrix(model), input.normal));
    output.color = input.color;
    output.texCoord = materialUv(input.texCoord);
    output.lodFade = objectLodFade(instanceId);
    output.impostorCard = float2(0.0, 0.0);
    if (material().impostorCards != 0u)
    {
        // Kierunek liczony od początku obiektu, nie od wierzchołka - cały prostokąt musi dostać tę samą decyzję.
        const float3 origin = mul(model, float4(0.0, 0.0, 0.0, 1.0)).xyz;
        output.impostorCard = impostorCardOffset(output.worldNormal, cameraPos.xyz - origin);
        if (!impostorCardPossible(output.impostorCard))
            output.position = float4(2.0, 2.0, 2.0, 1.0);   // prostokąt w jednym punkcie poza kadrem - nic nie rysuje
    }
    return output;
}

// Piksel impostora: liść odczytany z atlasu (kolor i normalna w układzie prostokąta). Metaliczność i chropowatość są
// jedne dla całego drzewa - z jego głównego materiału.
GBufferOutput shadeImpostor(VertexOutput input)
{
    const MaterialData mat = material();
    const int3 texel = impostorTexel(mat.baseColorTextureSet, input.texCoord);
    const float4 color = textures[mat.baseColorTextureSet].Load(texel);
    const float3 normalTexel = textures[mat.normalTextureSet].Load(texel).xyz;
    SurfaceData surf = surfaceDefaults();
    surf.albedo = color.rgb * mat.baseColorFactor.rgb;
    surf.alpha = 1.0;
    surf.metallic = mat.metallicFactor;
    surf.roughness = mat.roughnessFactor;
    surf.normal = perturbNormal(normalize(input.worldNormal), input.worldPos, input.texCoord, normalTexel, mat.bumpIntensity);
    surf.worldPos = input.worldPos;
    // Jedno odrzucenie dla trzech powodów: przejście LOD, sąsiedni prostokąt i próg alfy (shared/object/lod_fade.slang).
    if (lodFadeHides(input.position.xy, input.lodFade) || impostorCardHides(input.position.xy, input.impostorCard)
        || color.a < mat.alphaMaskCutoff)
        discard;
    return packGBuffer(surf);
}

/**
 * @brief Fragment Shader dla geometrii.
 * 
 * Przekazuje interpolowane atrybuty wierzchołków do metody `shadeGBuffer`
 * w celu zapisu do tekstur G-Buffera.
 */
GBufferOutput fragmentMain(VertexOutput input, bool frontFace : SV_IsFrontFace)
{
    if (material().impostorCards != 0u)
        return shadeImpostor(input);
    return shadeGBuffer(input, frontFace, true);
}

/**
 * @brief Fragment Shader pełnych obiektów (bez dziur z alfy, poza przejściem LOD) - bez discard.
 *
 * Karta wie wtedy, że każdy piksel trójkąta powstanie, więc sprawdza i ZAPISUJE głębokość przed shaderem (early-Z).
 */
[earlydepthstencil]
GBufferOutput fragmentOpaqueMain(VertexOutput input, bool frontFace : SV_IsFrontFace)
{
    return shadeGBuffer(input, frontFace, false);
}
