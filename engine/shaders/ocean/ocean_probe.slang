// =====================================================================================
// Wysokość fali dokładnie nad (albo pod) kamerą - OceanWaves, object/ocean_waves.cpp.
//
// CPU musi wiedzieć, czy kamera jest pod wodą, a fale zna tylko karta: jeden wątek compute czyta gotowe mapy
// przesunięcia i zapisuje jedną liczbę do bufora, który CPU odczyta, gdy klatka się skończy.
// =====================================================================================

import ocean.ocean_common;   // obrót łat kaskad

struct OceanProbePush
{
    float4 cascadeLength;   // xyz = bok łaty kaskady [m]
    float2 camera;          // położenie kamery (x, z)
    float2 pad;
};
[[vk::push_constant]] ConstantBuffer<OceanProbePush> push;

// Mapy przesunięcia kaskad (x, wysokość, z, piana), poziom 0 - te same obrazy, które zapisuje ocean_fft.slang.
[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> displacement0;
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> displacement1;
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> displacement2;
[[vk::binding(3, 0)]] RWStructuredBuffer<float> surfaceHeight;   // wynik [m] względem spokojnej wody

// Jeden teksel mapy kaskady c; łata się powtarza, więc numer jest zawijany (& działa też dla ujemnych).
float3 loadDisplacement(int2 texel, uint c)
{
    const uint2 t = uint2(texel & (int(kCascadeResolution) - 1));
    if (c == 0u) return displacement0[t].xyz;
    if (c == 1u) return displacement1[t].xyz;
    return displacement2[t].xyz;
}

// Przesunięcie punktu tafli p (x, wysokość, z) z wszystkich kaskad. Obraz do zapisu nie ma samplera, więc średnią
// z 4 sąsiednich tekseli (filtr dwuliniowy) liczymy sami.
float3 displacementAt(float2 p)
{
    float3 offset = float3(0.0, 0.0, 0.0);
    for (uint c = 0u; c < kCascadeCount; ++c)
    {
        const float2 position = toPatch(p, c) / push.cascadeLength[c] * kCascadeResolution - 0.5;
        const int2 t = int2(floor(position));
        const float2 f = position - floor(position);
        const float3 top = lerp(loadDisplacement(t, c), loadDisplacement(t + int2(1, 0), c), f.x);
        const float3 bottom = lerp(loadDisplacement(t + int2(0, 1), c), loadDisplacement(t + int2(1, 1), c), f.x);
        const float3 d = lerp(top, bottom, f.y);
        const float2 horizontal = toWorld(d.xz, c);
        offset += float3(horizontal.x, d.y, horizontal.y);
    }
    return offset;
}

// Fale przesuwają punkty tafli także w poziomie, więc nad kamerą jest punkt, który wystartował obok. Szukamy go
// kolejnymi przybliżeniami: p = kamera - przesunięcie(p).
[numthreads(1, 1, 1)]
void mainSurfaceHeight()
{
    float2 p = push.camera;
    for (int i = 0; i < 8; ++i) p = push.camera - displacementAt(p).xz;
    surfaceHeight[0] = displacementAt(p).y;
}
