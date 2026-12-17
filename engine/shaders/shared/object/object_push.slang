// Push constants obiektu - małe dane "na polecenie rysowania", wysyłane razem z nim (bez bufora).
// Układ bajtów = struktura ObjectPushConstants w engine/render/push_constants.h (80 B) - nowe pole dopisujemy
// w OBU miejscach, w tej samej kolejności. Tylko to, co zmienia się między rysowaniami: macierz obiektu, numer
// rekordu materiału, instancing i przejście LOD. Parametry materiału czytamy z bufora materiałów klatki
// (shared/material/material_data.slang) - rekord wskazuje materialIndex.

import shared.material.material_data;
import shared.object.instancing;

struct PushConstants
{
    column_major float4x4 model;            // macierz świata obiektu
    uint materialIndex;                     // rekord w buforze materiałów (MaterialData)
    uint instanceBase;                      // instancing: pierwsza macierz w buforze instancji (shared/object/instancing.slang)
    uint useInstances;                      // != 0: macierz obiektu z bufora instancji zamiast pola model
    float lodFade;                          // płynne przejście poziomów LOD (shared/object/lod_fade.slang), 0 - wyłączone
};
[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// Dostawca numeru rekordu materiału dla shared/material/material_data.slang (material(), material*()).
export uint currentMaterialIndex()
{
    return push.materialIndex;
}

// Dostawcy pól instancingu dla shared/object/instancing.slang (objectModel).
export float4x4 drawModel() { return push.model; }
export uint drawInstanceBase() { return push.instanceBase; }
export uint drawUseInstances() { return push.useInstances; }
