// Bliska płaszczyzna kostki cieni światła punktowego (= kPointShadowNear w renderer_impl.h).
static const float kPointShadowNear = 0.5;
// Światło lokalne (punktowe, reflektor): "range" to odległość połowy jasności, a światło i jego cień sięgają
// do range * kLightReachFactor (= kLightReachFactor w renderer_impl.h - zasięg mapy cieni).
static const float kLightReachFactor = 2.5;

/**
 * @brief Struktura opisująca dane pojedynczego źródła światła (Light Data).
 * 
 * Zdefiniowana w sposób zgodny z wyrównaniem std140/std430, aby zapobiec 
 * problemom z rozbieżnością ułożenia danych w pamięci na CPU (C++) i GPU (HLSL/SPIR-V).
 * Każda zmienna typu float4 lub float4x4 jest wyrównana do 16 bajtów.
 */
struct LightData {
    column_major float4x4 lightViewProj[4]; // Dla directional light: 4 kaskady, dla pozostałych używany jest element 0
    float4 position;    // xyz = pozycja świata, w = indeks warstwy tekstury mapy cieni
    float4 direction;   // xyz = wektor kierunkowy - ZAWSZE jednostkowy (normalizuje go CPU w setLights, renderer_core.cpp),
                        //       więc shadery używają go wprost, bez normalize; światło kierunkowe: kierunek DO słońca;
                        // w = typ światła (1.0 = directional, 2.0 = point, 3.0 = spot)
    float4 color;       // rgb = kolor światła, w = intensywność (siła świecenia)
    float4 params;      // x = cosinus kąta wewnętrznego, y = cosinus kąta zewnętrznego, z = zasięg (słońce: 1 = cienie gasną przy horyzoncie), w = liczba kaskad
};

// Rozmiar źródła światła dla miękkich cieni RT (LightComponent::sourceSize, zapis w renderer_core.cpp): słońce -
// tangens promienia kątowego tarczy (params.x, u świateł kierunkowych wolne), lokalne - promień świecącej kuli
// w jednostkach świata (lightViewProj[1] na przekątnej - u nich wolna, [0][0] to siła cienia z atlasu).
float lightSourceSize(LightData light)
{
    if (uint(light.direction.w) == 1u) return light.params.x;
    return light.lightViewProj[1][1][1];
}
