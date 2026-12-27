static const uint kMaxBones = 64u;   // najwięcej kości szkieletu (= kMaxBones w rt/rt_skin.slang i renderer)

import shared.lighting.light_types;

import shared.frame.globals;   // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)

import shared.object.object_push;   // push constants obiektu + rekord materiału (push_constants.h)
import shared.math.normal_matrix;   // normalMatrix - macierz normalnych (poprawna też przy nierównej skali)


struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float3 color : COLOR;
    [[vk::location(1)]] float2 texCoord : TEXCOORD0;
    [[vk::location(2)]] float3 worldNormal : TEXCOORD3;
    [[vk::location(3)]] float3 worldPos : TEXCOORD4;
    // Przejście poziomów LOD (shared/object/lod_fade.slang) - stałe dla całego obiektu, więc bez interpolacji.
    [[vk::location(4)]] nointerpolation float lodFade : LODFADE;
    // Impostor: odchylenie prostokąta od kierunku do kamery (shared/object/impostor_cards.slang), zwykłe siatki - 0.
    [[vk::location(5)]] nointerpolation float2 impostorCard : IMPOSTORCARD;
};

import shared.material.gbuffer_output;   // GBufferOutput i packGBuffer (wspólne z terenem)

import shared.material.material_sampling;   // triplanar, emisja materiału
import shared.material.material_data;
import shared.material.surface;
import shared.object.lod_fade;   // lodFadeHides - płynne przejście poziomów szczegółów
import shared.material.cutout;   // alfa liści poprawiona o poziom mipmapy
import shared.frame.bindless;

/**
 * @brief Funkcja pomocnicza cieniująca i zapisująca dane w strukturze G-Buffera.
 * @param frontFace SV_IsFrontFace - czy widzimy przednią stronę trójkąta. Materiał dwustronny (Material::cullMode = Disabled)
 *        rysuje też tylną stronę - wtedy normalną odwracamy, żeby tylna strona była oświetlona jak przednia (spadochron od spodu,
 *        liście, kartka). Przy zwykłym materiale tylne ściany są odrzucane, więc tu zawsze przychodzi przednia.
 * @param cutout czy odrzucać piksele o alfie poniżej progu materiału i z przejścia LOD. false (stała z punktu wejścia) usuwa discard z
 *        shadera, a wtedy karta zapisuje głębokość przed nim.
 */
GBufferOutput shadeGBuffer(VertexOutput input, bool frontFace, bool cutout)
{
    // 1. Odczyt koloru podstawowego i splattingu warstw terenu (jeśli włączony)
    const MaterialData mat = material();   // rekord materiału z bufora materiałów (shared/material/material_data.slang)
    const float3 geomNormal = normalize(input.worldNormal);
    // Paralaksa: UV przesunięte tak, jakby powierzchnia miała relief z mapy wysokości (wszystkie tekstury materiału).
    const float2 uv = parallaxUv(input.texCoord, input.worldPos, frontFace ? geomNormal : -geomNormal);
    float4 baseColor = sampleMaterialTexture(mat.baseColorTextureSet, uv, input.worldPos, geomNormal)
                       * float4(input.color, 1.0) * mat.baseColorFactor;

    if (terrainLayerCount(mat) > 0)
    {
        float invWorldSize = (mat.layerWorldSize > 0.0001) ? (1.0 / mat.layerWorldSize) : 0.0;
        float2 maskUv = (input.worldPos.xz - push.model[3].xz) * invWorldSize;

        uint n = min(terrainLayerCount(mat), 12u);
        float4 result = textures[layerBaseTextureSet(mat, 0u)].Sample(globalSampler, input.texCoord);
        for (uint i = 1; i < n; ++i)
        {
            float4 layerColor = textures[layerBaseTextureSet(mat, i)].Sample(globalSampler, input.texCoord);
            float maskVal = saturate(textures[layerMaskTextureSet(mat, i)].Sample(globalSampler, maskUv).r);
            result = lerp(result, layerColor, maskVal);
        }
        baseColor = result * float4(input.color, 1.0) * mat.baseColorFactor;
    }

    if (cutout)
    {
        // Jedno odrzucenie dla obu powodów: przejście LOD i próg alfy (dlaczego nie dwa - shared/object/lod_fade.slang).
        // Alfa policzona przed warunkiem, bo cutoutAlpha używa pochodnych ekranowych - w `||` liczyłaby ją część pikseli.
        const float alpha = cutoutAlpha(textures[mat.baseColorTextureSet], globalSampler, uv, baseColor.a);
        if (lodFadeHides(input.position.xy, input.lodFade) || alpha < mat.alphaMaskCutoff)
            discard;
    }

    // 2. Powierzchnia: normalna (z mapą normalnych) i parametry PBR - zapis wspólną funkcją packGBuffer.
    SurfaceData surf = surfaceDefaults();
    surf.albedo = baseColor.rgb;
    surf.alpha = 1.0;
    float3 metallicRoughness = sampleMaterialTexture(mat.physicalDescriptorTextureSet, uv, input.worldPos, geomNormal).bga;
    surf.metallic = metallicRoughness.x * mat.metallicFactor;
    surf.roughness = metallicRoughness.y * mat.roughnessFactor;
    surf.ao = sampleMaterialTexture(mat.occlusionTextureSet, uv, input.worldPos, geomNormal).r;
    surf.emissive = materialEmission(sampleMaterialTexture(mat.emissiveTextureSet, uv, input.worldPos, geomNormal).rgb);
    const float3 faceNormal = frontFace ? geomNormal : -geomNormal;
    surf.normal = materialNormal(faceNormal, input.worldPos, input.texCoord, uv);
    surf.worldPos = input.worldPos;
    applyMaterialLayers(surf);   // G-Buffer zapisuje z nich lakier
    return packGBuffer(surf);
}
