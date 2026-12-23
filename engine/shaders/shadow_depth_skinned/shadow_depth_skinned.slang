static const uint kMaxBones = 64u;   // najwięcej kości szkieletu (= kMaxBones w rt/rt_skin.slang i renderer)

import shared.object.shadow_push;   // blok push constants (układ jak w push_constants.h)

// Bufor macierzy transformacji kości (Set 1 / space1)
struct BoneBuffer
{
    column_major float4x4 boneMatrices[kMaxBones];
};
[[vk::binding(0, 1)]] ConstantBuffer<BoneBuffer> bones;

struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(3)]] float2 texCoord : TEXCOORD0;
    [[vk::location(4)]] uint4 joints : JOINTS;       // Indeksy kości wpływających na ten wierzchołek
    [[vk::location(5)]] float4 weights : WEIGHTS;     // Wagi (siła wpływu) poszczególnych kości
};

struct VertexOutput
{
    float4 position : SV_Position;
    [[vk::location(0)]] float2 texCoord : TEXCOORD0;
};

import shared.frame.globals;   // UBO klatki, tablica tekstur bindless i jej sampler (wspólne dla wszystkich shaderów)
import shared.frame.bindless;
import shared.material.cutout;   // alfa poprawiona o poziom mipmapy (jak w G-Bufferze)

/**
 * @brief Shader wierzchołków dla cieni obiektów animowanych szkieletowo (Skinned Shadow VS).
 * 
 * Transformuje wierzchołki na podstawie przypisanych kości (Skeletal Skinning) 
 * przed ich projekcją do przestrzeni rzutowania światła. 
 * Zapobiega to powstawaniu cieni w pozycji statycznej (tzw. T-pose), sprawiając, 
 * że cienie poruszają się synchronicznie wraz z animowaną postacią.
 */
VertexOutput vertexMain(VertexInput input)
{
    // Zabezpieczenie przed wyjściem indeksu kości poza dopuszczalny zakres tablicy
    uint4 clampedJoints = min(input.joints, (uint4)(kMaxBones - 1u));

    // Normalize weights
    float4 w = input.weights;
    float wSum = w.x + w.y + w.z + w.w;
    if (wSum > 0.0001) w /= wSum;
    else w = float4(1.0, 0.0, 0.0, 0.0);

    // LBS: weighted sum of 4 bone matrices
    float4x4 skinMat = bones.boneMatrices[clampedJoints.x] * w.x
                     + bones.boneMatrices[clampedJoints.y] * w.y
                     + bones.boneMatrices[clampedJoints.z] * w.z
                     + bones.boneMatrices[clampedJoints.w] * w.w;

    // Deformacja pozycji wierzchołka kośćmi (Skinning)
    float4 skinnedPos = mul(skinMat, float4(input.position, 1.0));
    float4 worldPos = mul(push.model, skinnedPos);

    VertexOutput output;
    output.position = mul(push.lightViewProj, worldPos);
    output.texCoord = input.texCoord;
    return output;
}

/**
 * @brief Shader pikseli (Shadow Pass Cutout PS).
 */
void fragmentMain(VertexOutput input)
{
    if (push.alphaCutoff > 0.0)
    {
        const float alpha = cutoutAlpha(textures[push.baseColorTextureSet], globalSampler, input.texCoord,
                                        textures[push.baseColorTextureSet].Sample(globalSampler, input.texCoord).a);
        if (alpha < push.alphaCutoff)
            discard;
    }
}
