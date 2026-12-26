import shared.lighting.surface_lighting;   // wspólne oświetlenie, cienie i atmosfera

import shared.frame.globals;   // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)

import shared.object.object_push;   // push constants obiektu + rekord materiału (push_constants.h)
import shared.math.normal_matrix;   // normalMatrix - macierz normalnych (poprawna też przy nierównej skali)
import shared.material.material_sampling;   // UV materiału, triplanar, emisja
import shared.material.glass;               // szkło: załamanie i rozmycie kopii sceny
import shared.material.surface;
import shared.material.material_data;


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

/**
 * @brief Shader wierzchołków (Vertex Shader).
 * 
 * Transformuje pozycję wierzchołka do przestrzeni ekranu (SV_Position) oraz 
 * wylicza wektor normalny i pozycję w przestrzeni świata (World Space), niezbędne 
 * do prawidłowego wyliczenia kierunków światła w shaderze fragmentów.
 */
VertexOutput vertexMain(VertexInput input)
{
    float4 worldPos4 = mul(push.model, float4(input.position, 1.0));
    VertexOutput output;
    output.position = mul(proj, mul(view, worldPos4));
    output.worldPos = worldPos4.xyz;
    
    // Transformacja wektora normalnego do przestrzeni świata.
    // Normalną mnożymy przez macierz normalnych (odwrotność transponowanej 3x3 modelu) - patrz shared/math/normal_matrix.slang.
    output.worldNormal = normalize(mul(normalMatrix(push.model), input.normal));
    output.color = input.color;
    output.texCoord = materialUv(input.texCoord);
    output.matColor = material().baseColorFactor;
    return output;
}

/**
 * @brief Shader pikseli (Fragment/Pixel Shader).
 * 
 * Wykonuje pełny rendering materiału bazując na standardzie PBR:
 * - Pobiera tekstury wejściowe (Albedo, Normal Map, Physical Descriptor, AO, Emissive).
 * - Rekonstruuje przestrzeń TBN (Tangent, Bitangent, Normal) za pomocą pochodnych ekranowych (ddx/ddy).
 * - Realizuje test przezroczystości (Alpha Cutout) na podstawie maski.
 * - Iteruje po źródłach światła, wyliczając ich wpływ za pomocą Cook-Torrance BRDF.
 */
float4 fragmentMain(VertexOutput input, bool frontFace : SV_IsFrontFace) : SV_Target0
{
    // Kolor bazowy (tekstura x kolor wierzchołka x kolor materiału); poniżej progu alfy - piksel odrzucony.
    // Materiał dwustronny (cullMode = Disabled) rysuje też tylną stronę trójkąta - jej normalną odwracamy (jak
    // shadeGBuffer), inaczej patrzy od kamery: Fresnel = 1 i szkło/plastik od środka świeci białym odbiciem.
    const float3 geomNormal = frontFace ? normalize(input.worldNormal) : -normalize(input.worldNormal);
    // Paralaksa: UV przesunięte tak, jakby powierzchnia miała relief z mapy wysokości (wszystkie tekstury materiału).
    const float2 uv = parallaxUv(input.texCoord, input.worldPos, geomNormal);
    const MaterialData mat = material();   // rekord czytany raz (240 B), nie przy każdym polu
    float4 baseColor = sampleMaterialTexture(mat.baseColorTextureSet, uv, input.worldPos, geomNormal)
                       * float4(input.color, 1.0) * input.matColor;
    if (baseColor.a < mat.alphaMaskCutoff)
        discard;

    // Powierzchnia: glTF trzyma metaliczność (B) i chropowatość (G) w jednej teksturze.
    SurfaceData s = surfaceDefaults();
    s.albedo = baseColor.rgb;
    s.alpha = baseColor.a;
    float3 metallicRoughness = sampleMaterialTexture(mat.physicalDescriptorTextureSet, uv, input.worldPos, geomNormal).bga;
    s.metallic = metallicRoughness.x * mat.metallicFactor;
    s.roughness = metallicRoughness.y * mat.roughnessFactor;
    s.ao = sampleMaterialTexture(mat.occlusionTextureSet, uv, input.worldPos, geomNormal).r;
    s.emissive = materialEmission(sampleMaterialTexture(mat.emissiveTextureSet, uv, input.worldPos, geomNormal).rgb);
    s.normal = materialNormal(geomNormal, input.worldPos, input.texCoord, uv);
    s.worldPos = input.worldPos;
    applyMaterialLayers(s);   // lakier, meszek, rozpraszanie, opalizacja
    applyMaterialAnisotropy(s, input.texCoord);   // metal szczotkowany (kierunek z osi u tekstury)

    // Szkło (Material::transmission): przez obiekt widać scenę za nim - kolor jest pełny (alfa 1).
    const float4 optics = materialOptics();
    if (optics.x > 0.0 && sceneColorTextureIndex != 0u)
        return float4(shadeGlass(s, optics.x, optics.y, optics.z, materialDispersion(), input.position.xy), 1.0);

    // Oświetlenie (z cieniami) i atmosfera - te same funkcje co w przebiegu deferred.
    return float4(shadeSurfaceForward(s), s.alpha);
}
