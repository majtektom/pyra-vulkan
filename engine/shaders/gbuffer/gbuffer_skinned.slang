import gbuffer.gbuffer_common;
import shared.material.material_sampling;
import shared.math.normal_matrix;
import shared.frame.globals;
import shared.material.gbuffer_output;
import shared.object.object_push;

// Bufor macierzy kości w przestrzeni 1 (Set 1 / space1)
struct BoneBuffer
{
    column_major float4x4 boneMatrices[kMaxBones];
};
[[vk::binding(0, 1)]] ConstantBuffer<BoneBuffer> bones;

struct VertexInput
{
    [[vk::location(0)]] float3 position : POSITION;
    [[vk::location(1)]] float3 normal : NORMAL;
    [[vk::location(2)]] float3 color : COLOR;
    [[vk::location(3)]] float2 texCoord : TEXCOORD0;
    [[vk::location(4)]] uint4 joints : JOINTS;       // Indeksy wpływających kości
    [[vk::location(5)]] float4 weights : WEIGHTS;     // Wagi wpływów kości
};

/**
 * @brief Vertex Shader dla animowanej szkieletowo geometrii w renderingu odroczonym (Deferred Skinned VS).
 * 
 * Wykonuje deformację pozycji wierzchołków i kierunków normalnych na podstawie kości,
 * a następnie przekształca je do przestrzeni rzutowania kamery.
 */
VertexOutput vertexMain(VertexInput input)
{
    // Zabezpieczenie zakresu indeksów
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

    // Position: skinning then entity transform
    float4 skinnedPos = mul(skinMat, float4(input.position, 1.0));
    float4 worldPos4 = mul(push.model, skinnedPos);

    // Normalna: kości (w = 0 - bez przesunięcia; kości to obrót i skala równa), potem macierz normalnych modelu -
    // poprawna także przy nierównej skali encji (shared/math/normal_matrix.slang).
    float3 skinnedNormal = mul(skinMat, float4(input.normal, 0.0)).xyz;
    float3 worldNormal = mul(normalMatrix(push.model), skinnedNormal);

    VertexOutput output;
    output.position = mul(proj, mul(view, worldPos4));
    output.worldPos = worldPos4.xyz;
    output.worldNormal = normalize(worldNormal);
    output.color = input.color;
    output.texCoord = materialUv(input.texCoord);
    output.impostorCard = float2(0.0, 0.0);
    output.lodFade = 0.0;   // postacie animowane nie mają poziomów LOD
    return output;
}

/**
 * @brief Fragment Shader dla animowanej szkieletowo geometrii.
 */
GBufferOutput fragmentMain(VertexOutput input, bool frontFace : SV_IsFrontFace)
{
    return shadeGBuffer(input, frontFace, true);
}