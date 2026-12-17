// Push constants map cieni (zwykłe i animowane siatki).
// Układ = ShadowPushConstants w engine/render/push_constants.h (144 B).
import shared.object.instancing;

struct PushConstants
{
    column_major float4x4 model;         // macierz transformacji obiektu
    column_major float4x4 lightViewProj; // widok-projekcja światła (kaskada słońca albo światło lokalne)
    float alphaCutoff;                   // > 0: odrzucanie przezroczystych pikseli (liście)
    uint baseColorTextureSet;            // indeks tekstury albedo w tablicy bindless
    uint instanceBase;                   // instancing: pierwsza macierz w buforze instancji (shared/object/instancing.slang)
    uint useInstances;                   // != 0: macierz obiektu z bufora instancji zamiast pola model
};
[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// Dostawcy pól instancingu dla shared/object/instancing.slang (objectModel).
export float4x4 drawModel() { return push.model; }
export uint drawInstanceBase() { return push.instanceBase; }
export uint drawUseInstances() { return push.useInstances; }
