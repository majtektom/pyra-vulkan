#ifndef SHARED_INSTANCING_HLSL
#define SHARED_INSTANCING_HLSL

// Macierz świata obiektu dla shaderów wierzchołków G-Buffera i map cieni. Renderer łączy kolejne paczki z tą samą
// siatką i tym samym materiałem w jedno rysowanie z wieloma instancjami: wtedy useInstances != 0, a macierz każdej
// kopii leży w buforze instancji klatki (globals.hlsl, binding 3) pod indeksem instanceBase + SV_InstanceID.
// Pojedyncza paczka - jak dawniej, macierz z push constants (pole model).
// Wymaga wcześniej: bloku push constants (shared/object_push.hlsl albo shared/shadow_push.hlsl) i globals.hlsl.
// Rysowanie zawsze z firstInstance = 0 - SV_InstanceID liczy się wtedy od zera niezależnie od tego, jak kompilator tłumaczy SV_InstanceID.
float4x4 objectModel(uint instanceId)
{
    return useInstances != 0u ? instanceData[instanceBase + instanceId].model : model;
}

#endif
