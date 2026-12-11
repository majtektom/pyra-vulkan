#ifndef SHARED_CUBE_MAP_HLSL
#define SHARED_CUBE_MAP_HLSL

// =====================================================================================
// Sześcienna mapa otoczenia (cubemap): 6 kwadratowych ścian, każda patrzy w jedną stronę osi (+X, -X, +Y, -Y, +Z, -Z).
// Karta graficzna szuka koloru w kierunku d tak: wybiera ścianę osi, w której |d| jest największe, i położenie na
// niej (s, t). cubeFaceDirection robi to samo w drugą stronę: z numeru ściany i punktu (s, t) w -1..1 (t rośnie
// w dół obrazu, jak wiersze tekstury) daje kierunek. Tabela jak w specyfikacji Vulkana - dzięki temu niebo
// narysowane w te kierunki (renderer_ibl.cpp) próbkuje się potem zwykłym TextureCube.SampleLevel(kierunek).
// =====================================================================================

// Kierunek (nieznormalizowany) dla punktu st ściany face.
float3 cubeFaceDirection(uint face, float2 st)
{
    const float s = st.x;
    const float t = st.y;
    switch (face)
    {
        case 0u: return float3(1.0, -t, -s);    // +X
        case 1u: return float3(-1.0, -t, s);    // -X
        case 2u: return float3(s, 1.0, t);      // +Y (niebo nad głową)
        case 3u: return float3(s, -1.0, -t);    // -Y (ziemia)
        case 4u: return float3(s, -t, 1.0);     // +Z
        default: return float3(-s, -t, -1.0);   // -Z
    }
}

#endif
