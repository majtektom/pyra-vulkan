#ifndef SHARED_OBJECT_PUSH_HLSL
#define SHARED_OBJECT_PUSH_HLSL

// Push constants obiektu - małe dane "na polecenie rysowania", wysyłane razem z nim (bez bufora).
// Układ bajtów = struktura ObjectPushConstants w engine/render/push_constants.h (80 B) - nowe pole dopisujemy
// w OBU miejscach, w tej samej kolejności. Tylko to, co zmienia się między rysowaniami: macierz obiektu, numer
// rekordu materiału, instancing i przejście LOD. Parametry materiału czytamy z bufora materiałów klatki
// (shared/material_data.hlsl, dołączany niżej) - rekord wskazuje materialIndex.
[[vk::push_constant]]
cbuffer PushConstants
{
    column_major float4x4 model;            // macierz świata obiektu
    uint materialIndex;                     // rekord w buforze materiałów (MaterialData)
    uint instanceBase;                      // instancing: pierwsza macierz w buforze instancji (shared/instancing.hlsl)
    uint useInstances;                      // != 0: macierz obiektu z bufora instancji zamiast pola model
    float lodFade;                          // płynne przejście poziomów LOD (shared/lod_fade.hlsl), 0 - wyłączone
};

// Rekord materiału tego obiektu (bufor materiałów + funkcje material*()).
#include "shared/material_data.hlsl"

#endif
