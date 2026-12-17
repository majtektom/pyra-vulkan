// =====================================================================================
// Skinning dla śledzenia promieni: postać animowana kośćmi (glTF) jest wyginana dopiero w shaderze wierzchołków
// G-Buffera (gbuffer_skinned.slang) - bufor siatki trzyma pozę spoczynkową. BVH potrzebuje wierzchołków w bieżącej
// pozie, więc ten przebieg liczy je tym samym wzorem (4 kości z wagami, macierze z tego samego UBO kości) i zapisuje
// do osobnego bufora (układ struct Vertex), z którego renderer_raytracing.cpp buduje BVH postaci co klatkę.
// Wierzchołki zostają w układzie modelu - macierz encji dokłada instancja TLAS.
// =====================================================================================

static const uint kMaxBones = 64u;        // = kMaxBones w gbuffer/gbuffer_common.slang
static const uint kVertexFloats = 11u;    // struct Vertex: pozycja, normalna, kolor, UV

struct SkinVertex                         // core/types.h
{
    uint4 joints;
    float4 weights;
};
struct BoneBlock
{
    float4x4 boneMatrices[kMaxBones];
};

[[vk::binding(0, 0)]] StructuredBuffer<float> sourceVertices;      // poza spoczynkowa (bufor siatki)
[[vk::binding(1, 0)]] StructuredBuffer<SkinVertex> skin;            // kości i wagi wierzchołków
[[vk::binding(2, 0)]] ConstantBuffer<BoneBlock> bones;              // macierze kości tej postaci (ta klatka)
[[vk::binding(3, 0)]] RWStructuredBuffer<float> skinnedVertices;   // wynik: poza bieżąca

struct SkinPush
{
    uint vertexCount;
};
[[vk::push_constant]] ConstantBuffer<SkinPush> pc;

// Jeden wątek = jeden wierzchołek: pozycja i normalna przez średnią ważoną macierzy 4 kości.
[numthreads(64, 1, 1)]
void mainSkin(uint3 id : SV_DispatchThreadID)
{
    const uint v = id.x;
    if (v >= pc.vertexCount) return;
    const uint base = v * kVertexFloats;
    const uint4 j = min(skin[v].joints, uint4(kMaxBones - 1u));
    float4 w = skin[v].weights;
    const float wSum = w.x + w.y + w.z + w.w;
    w = wSum > 0.0001 ? w / wSum : float4(1.0, 0.0, 0.0, 0.0);
    const float4x4 m = bones.boneMatrices[j.x] * w.x + bones.boneMatrices[j.y] * w.y +
                       bones.boneMatrices[j.z] * w.z + bones.boneMatrices[j.w] * w.w;
    const float3 pos = mul(m, float4(sourceVertices[base], sourceVertices[base + 1u], sourceVertices[base + 2u], 1.0)).xyz;
    const float3 nrm = mul(m, float4(sourceVertices[base + 3u], sourceVertices[base + 4u], sourceVertices[base + 5u], 0.0)).xyz;
    skinnedVertices[base] = pos.x;
    skinnedVertices[base + 1u] = pos.y;
    skinnedVertices[base + 2u] = pos.z;
    skinnedVertices[base + 3u] = nrm.x;
    skinnedVertices[base + 4u] = nrm.y;
    skinnedVertices[base + 5u] = nrm.z;
    for (uint k = 6u; k < kVertexFloats; ++k)   // kolor i UV bez zmian
        skinnedVertices[base + k] = sourceVertices[base + k];
}
