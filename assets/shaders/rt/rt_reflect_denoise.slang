// =====================================================================================
// Odbicia RT, kroki 2-3 (krok 1 - promienie: rt/rt_reflect.slang).
//
// mainReflectTemporal - uśrednianie w czasie jak w oświetleniu RT (reprojekcja punktu powierzchni), ale krótsze
//                       i ostrożniejsze: odbicie przesuwa się po powierzchni, gdy rusza się kamera, więc stara
//                       wartość tego samego punktu może pokazywać co innego. Dlatego (1) gładkie powierzchnie
//                       pamiętają mało klatek (lustro 4, chropowate do 24 - tam rozrzut promieni wymaga średniej),
//                       (2) historię przycinamy do zakresu bieżących wartości sąsiednich pikseli - jeśli odbicie
//                       się przesunęło, stara barwa wypada poza zakres i nie zostawia smugi.
// mainReflectFilter   - rozmycie 5 x 5 (odstęp 1, potem 2) z wagą głębokości, normalnej i chropowatości; zasięg rośnie
//                       z chropowatością (lustro - bez rozmycia). Ostatni przebieg zapisuje wynik "przemnożony przez
//                       wagę" (rgb * w, w) - deferred czyta go filtrowaniem dwuliniowym i dzieli przez w, więc piksele
//                       bez odbicia RT (tło, matowe) nie przyciemniają sąsiadów.
// Wynik (połowa rozdzielczości) czyta deferred zamiast mapy nieba w environmentSpecular (rt_lighting.hlsl).
// =====================================================================================

#include "shared/globals.hlsl"
#include "shared/gbuffer_output.hlsl"     // gbufferWorldPosition
#include "rt/rt_push_common.slang"        // parametry przebiegu (rt.*)

[[vk::binding(0, 1)]] Texture2D<float4> rawIn;            // promienie tej klatki: rgb - światło, a - chropowatość (< 0 - brak)
[[vk::binding(4, 1)]] Texture2D<float4> geometryIn;       // bieżąca klatka: normalna + głębokość (rt_reflect.slang)
[[vk::binding(5, 1)]] Texture2D<float4> prevGeometryIn;   // poprzednia klatka
[[vk::binding(6, 1)]] Texture2D<float4> colorIn;          // światło do uśrednienia / rozmycia
[[vk::binding(7, 1)]] Texture2D<float4> prevHistoryIn;    // średnia z poprzednich klatek (a - liczba klatek)
[[vk::binding(8, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> colorOut;

// Pozycja świata piksela obrazu odbić (lewy górny piksel bloku 2 x 2, jak w rt_reflect.slang).
float3 reflectWorldPosition(uint2 q, float depth)
{
    const float2 uv = (float2(min(q * 2u, uint2(rt.fullWidth, rt.fullHeight) - 1u)) + 0.5) / float2(rt.fullWidth, rt.fullHeight);
    return gbufferWorldPosition(uv, depth);
}

// Waga odbicia RT względem mapy nieba: pełna do chropowatości 0,6, do 0,7 płynnie gaśnie (dalej tylko IBL).
float reflectionWeight(float roughness)
{
    return roughness < 0.0 ? 0.0 : 1.0 - smoothstep(0.6, 0.7, roughness);
}

// Średnia w czasie z przycięciem historii do zakresu sąsiadów.
[numthreads(8, 8, 1)]
void mainReflectTemporal(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= rt.outWidth || id.y >= rt.outHeight) return;
    const float4 geo = geometryIn.Load(int3(id.xy, 0));
    const float4 raw = colorIn.Load(int3(id.xy, 0));
    if (geo.w <= 0.0 || raw.a < 0.0)
    {
        colorOut[id.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }
    // Zakres bieżących wartości w otoczeniu 3 x 3 (tylko piksele z promieniem).
    float3 lo = raw.rgb;
    float3 hi = raw.rgb;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const int2 s = clamp(int2(id.xy) + int2(x, y), int2(0, 0), int2(rt.outWidth, rt.outHeight) - 1);
            const float4 n = colorIn.Load(int3(s, 0));
            if (n.a < 0.0) continue;
            lo = min(lo, n.rgb);
            hi = max(hi, n.rgb);
        }
    }
    float3 history = raw.rgb;
    float count = 0.0;
    if (rt.historyValid != 0u)
    {
        const float4 clip = mul(rt.prevViewProj, float4(reflectWorldPosition(id.xy, geo.w), 1.0));
        if (clip.w > 0.0)
        {
            const float2 uv = clip.xy / clip.w * 0.5 + 0.5;
            const int2 prev = int2(floor(uv * float2(rt.outWidth, rt.outHeight)));
            if (all(prev >= 0) && prev.x < int(rt.outWidth) && prev.y < int(rt.outHeight))
            {
                const float4 prevGeo = prevGeometryIn.Load(int3(prev, 0));
                const bool sameDepth = abs(prevGeo.w - clip.w) < 0.05 * clip.w;
                const bool sameNormal = dot(prevGeo.xyz, geo.xyz) > 0.8;
                if (prevGeo.w > 0.0 && sameDepth && sameNormal)
                {
                    const float4 h = prevHistoryIn.Load(int3(prev, 0));
                    history = clamp(h.rgb, lo, hi);
                    count = h.a;
                }
            }
        }
    }
    const float maxHistory = lerp(4.0, 24.0, saturate(raw.a / 0.4));
    count = min(count + 1.0, maxHistory);
    colorOut[id.xy] = float4(lerp(history, raw.rgb, 1.0 / count), count);
}

// Rozmycie z zachowaniem krawędzi; zasięg zależy od chropowatości piksela.
[numthreads(8, 8, 1)]
void mainReflectFilter(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= rt.outWidth || id.y >= rt.outHeight) return;
    const float4 geo = geometryIn.Load(int3(id.xy, 0));
    const float roughness = rawIn.Load(int3(id.xy, 0)).a;
    const bool finalPass = rt.pad0 != 0u;
    if (geo.w <= 0.0 || roughness < 0.0)
    {
        colorOut[id.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }
    // Udział sąsiadów: lustro (chropowatość < 0,05) - zero, od 0,3 - pełny.
    const float spread = saturate((roughness - 0.05) / 0.25);
    const float kernel[3] = {3.0 / 8.0, 1.0 / 4.0, 1.0 / 16.0};
    float3 sum = colorIn.Load(int3(id.xy, 0)).rgb * (kernel[0] * kernel[0]);
    float weightSum = kernel[0] * kernel[0];
    if (spread > 0.0)
    {
        [unroll]
        for (int y = -2; y <= 2; ++y)
        {
            [unroll]
            for (int x = -2; x <= 2; ++x)
            {
                if (x == 0 && y == 0) continue;
                const int2 s = int2(id.xy) + int2(x, y) * int(rt.filterStep);
                if (any(s < 0) || s.x >= int(rt.outWidth) || s.y >= int(rt.outHeight)) continue;
                const float4 sGeo = geometryIn.Load(int3(s, 0));
                const float sRoughness = rawIn.Load(int3(s, 0)).a;
                if (sGeo.w <= 0.0 || sRoughness < 0.0) continue;
                const float depthW = exp(-abs(sGeo.w - geo.w) / (0.02 * geo.w * float(rt.filterStep) + 1e-3));
                const float normalW = pow(saturate(dot(sGeo.xyz, geo.xyz)), 32.0);
                const float roughW = exp(-abs(sRoughness - roughness) * 20.0);
                const float w = kernel[abs(x)] * kernel[abs(y)] * depthW * normalW * roughW * spread;
                sum += colorIn.Load(int3(s, 0)).rgb * w;
                weightSum += w;
            }
        }
    }
    const float3 color = sum / weightSum;
    const float weight = reflectionWeight(roughness);
    colorOut[id.xy] = finalPass ? float4(color * weight, weight) : float4(color, weight);
}
