// =====================================================================================
// Oświetlenie RT (globalne oświetlenie, jedno odbicie), kroki 2-4 (krok 1 - promienie: rt/rt_gi.slang).
//
// mainShade    - światło, które przyniósł promień: niebo (pudło) albo trafiona powierzchnia oświetlona słońcem,
//                niebem, własnym świeceniem i odbitym światłem lokalnym (policzonym już w rt_gi.slang). Te same funkcje co oświetlenie deferred (ambientLight, sceneLights).
// mainTemporal - uśrednianie w czasie: jeden promień na piksel to szum, ale ten sam punkt świata był widoczny
//                w poprzednich klatkach - jego wartość z poprzedniej klatki (reprojekcja: gdzie ten punkt był na
//                ekranie) mieszamy z nową. Po ok. 32 klatkach to średnia z 32 promieni. Punkt, którego w poprzedniej
//                klatce nie było (inna głębokość/normalna - odsłonięty zza obiektu), zaczyna od nowa.
// mainFilter   - rozmycie à-trous ("z dziurami"): 13 próbek w rombie co `step` pikseli (1, 2, 4, 8 - cztery przebiegi
//                dają zasięg ~60 pikseli przy 52 odczytach), z wagą podobieństwa głębokości i normalnej - światło nie
//                przelewa się przez krawędzie obiektów.
// Wynik (połowa rozdzielczości) czyta deferred jako światło otoczenia zamiast ambientLight x GTAO (rt_lighting.slang).
// =====================================================================================

import shared.lighting.environment_lighting;   // ambientLight (niebo w harmonikach) - bez całego shadeSurface
import shared.material.gbuffer_output;     // gbufferWorldPosition
import rt.rt_push_common;        // parametry przebiegu (rt.*)
import shared.lighting.light_types;
import shared.lighting.pbr;
import shared.frame.globals;
import shared.frame.scene_lights;

// mainShade: wynik promieni (rt_gi.slang) -> światło z kierunku promienia.
[[vk::binding(0, 1)]] Texture2D<float4> hitAlbedoIn;
[[vk::binding(1, 1)]] Texture2D<float4> hitNormalIn;
[[vk::binding(2, 1)]] Texture2D<float4> hitEmissionIn;
[[vk::binding(3, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> radianceOut;
// mainTemporal / mainFilter:
[[vk::binding(4, 1)]] Texture2D<float4> geometryIn;       // bieżąca klatka: normalna + głębokość (rt_gi.slang)
[[vk::binding(5, 1)]] Texture2D<float4> prevGeometryIn;   // poprzednia klatka
[[vk::binding(6, 1)]] Texture2D<float4> colorIn;          // światło do uśrednienia / rozmycia
[[vk::binding(7, 1)]] Texture2D<float4> prevHistoryIn;    // średnia z poprzednich klatek (a - liczba klatek)
[[vk::binding(8, 1)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> colorOut;

// Światło, które przyniósł promień piksela.
[numthreads(8, 8, 1)]
void mainShade(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= rt.outWidth || id.y >= rt.outHeight) return;
    const int3 p = int3(id.xy, 0);
    const float4 hitN = hitNormalIn.Load(p);
    float3 radiance;
    if (hitN.w < 0.0)
    {
        // Pudło - niebo w kierunku promienia (harmoniki nieba; to samo światło, które daje ambientLight).
        radiance = ambientLight(hitN.xyz);
    }
    else
    {
        // Trafiona powierzchnia (matowa): słońce (jeśli ją widzi) i niebo, razy jej kolor, plus świecenie.
        const float4 albedoSun = hitAlbedoIn.Load(p);
        const float3 n = normalize(hitN.xyz);
        float3 direct = float3(0.0, 0.0, 0.0);
        if (directionalLightCount > 0u && albedoSun.a > 0.0)
        {
            const LightData sun = sceneLights[0];
            const float3 L = sun.direction.xyz;   // jednostkowy (LightData)
            direct = sun.color.rgb * sun.color.w * saturate(dot(n, L)) * albedoSun.a / PI;
        }
        radiance = albedoSun.rgb * (direct + ambientLight(n) * rt.hitSkyScale) + hitEmissionIn.Load(p).rgb;
    }
    radianceOut[id.xy] = float4(max(radiance, 0.0), 1.0);
}

// Pozycja świata piksela obrazu GI (lewy górny piksel bloku 2 x 2, jak w rt_gi_trace).
float3 giWorldPosition(uint2 q, float depth)
{
    const float2 uv = (float2(min(q * 2u, uint2(rt.fullWidth, rt.fullHeight) - 1u)) + 0.5) / float2(rt.fullWidth, rt.fullHeight);
    return gbufferWorldPosition(uv, depth);
}

// Średnia w czasie BEZ przycinania historii do zakresu sąsiadów (odbicia RT je mają - rt_reflect_denoise.slang).
// Jeden promień na piksel trafia w małe świecące rzeczy (neon, lampa-kula) rzadko: w większości klatek żaden promień
// z okolicy piksela ich nie widzi, więc zakres sąsiadów wypada prawie zerowy i przycinanie co klatkę ścinałoby
// poprawnie uśrednioną poświatę (sprawdzone - poświata neonu i kuli w 07 znikała). Ceną jest wolniejsza reakcja na
// nagłą zmianę światła (do maxHistory klatek); zasłonięcie i odsłonięcie wykrywa test głębokości i normalnej niżej.
// Średnia w czasie: nowa wartość + reprojekcja poprzedniej średniej.
[numthreads(8, 8, 1)]
void mainTemporal(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= rt.outWidth || id.y >= rt.outHeight) return;
    const float4 geo = geometryIn.Load(int3(id.xy, 0));
    const float3 current = colorIn.Load(int3(id.xy, 0)).rgb;
    if (geo.w <= 0.0)
    {
        colorOut[id.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }
    float3 history = current;
    float count = 0.0;
    if (rt.historyValid != 0u)
    {
        // Gdzie ten punkt świata był w poprzedniej klatce: rzut macierzą poprzedniej kamery.
        const float4 clip = mul(rt.prevViewProj, float4(giWorldPosition(id.xy, geo.w), 1.0));
        if (clip.w > 0.0)
        {
            const float2 uv = clip.xy / clip.w * 0.5 + 0.5;
            const int2 prev = int2(floor(uv * float2(rt.outWidth, rt.outHeight)));
            if (all(prev >= 0) && prev.x < int(rt.outWidth) && prev.y < int(rt.outHeight))
            {
                // Ten sam punkt? Głębokość z poprzedniej klatki zgadza się z odległością punktu od poprzedniej
                // kamery (clip.w = głębokość w jej układzie) i normalna podobna - inaczej odsłonięte tło.
                const float4 prevGeo = prevGeometryIn.Load(int3(prev, 0));
                const bool sameDepth = abs(prevGeo.w - clip.w) < 0.05 * clip.w;
                const bool sameNormal = dot(prevGeo.xyz, geo.xyz) > 0.8;
                if (prevGeo.w > 0.0 && sameDepth && sameNormal)
                {
                    const float4 h = prevHistoryIn.Load(int3(prev, 0));
                    history = h.rgb;
                    count = h.a;
                }
            }
        }
    }
    count = min(count + 1.0, rt.maxHistory);
    colorOut[id.xy] = float4(lerp(history, current, 1.0 / count), count);
}

// Rozmycie à-trous z zachowaniem krawędzi (głębokość, normalna).
[numthreads(8, 8, 1)]
void mainFilter(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= rt.outWidth || id.y >= rt.outHeight) return;
    const float4 geo = geometryIn.Load(int3(id.xy, 0));
    const float4 center = colorIn.Load(int3(id.xy, 0));
    if (geo.w <= 0.0)
    {
        colorOut[id.xy] = center;
        return;
    }
    // Wagi jądra B3 (1/16, 1/4, 3/8, 1/4, 1/16) - przybliżenie rozkładu Gaussa.
    const float kernel[3] = {3.0 / 8.0, 1.0 / 4.0, 1.0 / 16.0};
    float3 sum = float3(0.0, 0.0, 0.0);
    float weightSum = 0.0;
    [unroll]
    for (int y = -2; y <= 2; ++y)
    {
        [unroll]
        for (int x = -2; x <= 2; ++x)
        {
            // Romb zamiast kwadratu 5 x 5: 12 odległych rogów ma razem 14% wagi, a to prawie połowa odczytów.
            if (abs(x) + abs(y) > 2) continue;
            const int2 s = int2(id.xy) + int2(x, y) * int(rt.filterStep);
            if (any(s < 0) || s.x >= int(rt.outWidth) || s.y >= int(rt.outHeight)) continue;
            const float4 sGeo = geometryIn.Load(int3(s, 0));
            if (sGeo.w <= 0.0) continue;
            const float depthW = exp(-abs(sGeo.w - geo.w) / (0.02 * geo.w * float(rt.filterStep) + 1e-3));
            const float normalW = pow(saturate(dot(sGeo.xyz, geo.xyz)), 16.0);
            const float w = kernel[abs(x)] * kernel[abs(y)] * depthW * normalW;
            sum += colorIn.Load(int3(s, 0)).rgb * w;
            weightSum += w;
        }
    }
    colorOut[id.xy] = float4(weightSum > 0.0 ? sum / weightSum : center.rgb, center.a);
}
