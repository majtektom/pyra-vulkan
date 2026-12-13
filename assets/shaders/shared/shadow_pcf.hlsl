#ifndef SHARED_SHADOW_PCF_HLSL
#define SHARED_SHADOW_PCF_HLSL

#include "shared/light_types.hlsl"

/**
 * @brief Próbkuje mapę cieni z filtrowaniem PCF (Percentage Closer Filtering).
 * 
 * PCF wygładza schodkowane krawędzie cieni: kilka testów głębokości wokół punktu i średnia wyników.
 * Sprzętowy sampler porównujący (SamplerComparisonState) z filtrem liniowym sam miesza 2x2 teksele,
 * więc jedna próbka to już mały filtr. Liczba próbek zależy od shadowFilterQuality (preset jakości):
 *   0 - 1 próbka (twarda krawędź),
 *   1 - 4 próbki w ±0,5 teksela = filtr namiotowy 3x3 teksele,
 *   2 - bliska kaskada słońca: 9 próbek w ±1 teksel (szerszy namiot 4x4), reszta jak 1.
 * Światła lokalne (punktowe, reflektory) przy jakości >= 1: 9 próbek, a rozstaw rośnie z odległością od
 * źródła - cień przy ognisku jest ostry, dalej coraz bardziej miękki (jak półcień od dużego płomienia).
 * 
 * @param shadowMaps Tablica tekstur map cieni 2D (Texture2DArray).
 * @param shadowSampler Sampler porównujący (zwraca 1.0 jeśli punkt jest oświetlony, 0.0 jeśli w cieniu).
 * @param light Struktura danych źródła światła rzucającego cień.
 * @param worldPos Pozycja świata aktualnie cieniowanego piksela.
 * @param N Wektor normalny powierzchni w tym punkcie.
 * @return Współczynnik oświetlenia (1.0 = brak cienia, 0.0 = pełny cień, wartości pośrednie = półcień).
 */
float sampleShadowCascade(Texture2DArray<float> shadowMaps,
                          SamplerComparisonState shadowSampler,
                          LightData light,
                          float3 worldPos,
                          float3 N,
                          uint cascadeIndex,
                          bool highQuality)
{
    // Wyznaczenie kierunku od piksela do światła (L)
    float3 L = (light.direction.w == 1.0)
        ? normalize(light.direction.xyz)
        : normalize(light.position.xyz - worldPos);

    uint shadowWidth = 0;
    uint shadowHeight = 0;
    uint shadowLayers = 0;
    shadowMaps.GetDimensions(shadowWidth, shadowHeight, shadowLayers);

    float4x4 lightMatrix = light.lightViewProj[cascadeIndex];
    float ndotl = saturate(dot(N, L));
    float3 samplePos = worldPos;
    float bias;

    if (light.direction.w == 1.0)
    {
        // SŁOŃCE (rzut ortogonalny, kaskady).
        // Rozmiar teksela mapy cieni w jednostkach świata - odczytany z macierzy kaskady.
        // Wiersz 0 macierzy ortho*view to (1/r) * oś X światła, więc 1/|wiersz0| = r (połowa szerokości kaskady).
        // Dla kaskad dalekich teksel jest duży, dla bliskich mały - bias musi się z nim skalować.
        float rowLen = length(lightMatrix[0].xyz);
        float texelWorld = (rowLen > 1e-6) ? 2.0 / (rowLen * float(shadowWidth)) : 0.05;

        // Normal offset: próbkujemy mapę cieni z punktu odsuniętego od powierzchni wzdłuż normalnej
        // o 1,5-4 teksele (więcej dla powierzchni ustawionych bokiem do światła). To usuwa
        // "shadow acne" - paski, w których powierzchnia zacienia samą siebie.
        float normalOffset = texelWorld * (1.5 + 2.5 * (1.0 - ndotl));
        samplePos = worldPos + N * normalOffset;

        // Bias głębokości w jednostkach teksela (wiersz 2 = skala głębokości NDC na jednostkę świata).
        // Rośnie dla powierzchni ustawionych bokiem do światła, bo próbki PCF obok środka trafiają
        // wtedy w wyraźnie inną głębokość powierzchni.
        float slope = sqrt(max(1.0 - ndotl * ndotl, 0.0)) / max(ndotl, 0.2);   // tan(kąta padania), ograniczony
        bias = texelWorld * (0.6 + 0.6 * slope) * length(lightMatrix[2].xyz);
    }
    else if (light.direction.w == 2.0)
    {
        // Światło punktowe: normal offset o ok. 1,5 teksela ściany kostki w odległości piksela od światła
        // (teksel rośnie z odległością: 2 * d / rozdzielczość ściany przy kącie 90 stopni).
        float faceRes = float(shadowWidth) * 0.5 / 3.0;
        float dist = length(light.position.xyz - worldPos);
        samplePos = worldPos + N * (2.0 * dist / faceRes) * (1.0 + 1.5 * (1.0 - ndotl));
        bias = max(0.0004, 0.0015 * (1.0 - ndotl));
    }
    else
    {
        // Reflektor (rzut perspektywiczny): stały bias zależny od kąta padania.
        bias = max(0.0008, 0.0025 * (1.0 - ndotl));
    }

    float3 projCoords;
    uint cubeFace = 0u;
    if (light.direction.w == 2.0)
    {
        // Kostka cieni: 6 widoków po 90 stopni (ten sam układ co pointShadowFace w renderer_core.cpp).
        // Ściana = oś, wzdłuż której kierunek od światła do punktu jest najdłuższy; współrzędne jak w lookAt
        // (bok, góra, -przód) i perspective(90 st., near, far): głębokość = F/(F-n) - F*n / ((F-n) * d).
        float3 D = samplePos - light.position.xyz;
        float3 a = abs(D);
        float3 F, U;
        if (a.x >= a.y && a.x >= a.z) { cubeFace = D.x > 0.0 ? 0u : 1u; F = float3(D.x > 0.0 ? 1.0 : -1.0, 0, 0); U = float3(0, 1, 0); }
        else if (a.y >= a.z)          { cubeFace = D.y > 0.0 ? 2u : 3u; F = float3(0, D.y > 0.0 ? 1.0 : -1.0, 0); U = float3(0, 0, 1); }
        else                          { cubeFace = D.z > 0.0 ? 4u : 5u; F = float3(0, 0, D.z > 0.0 ? 1.0 : -1.0); U = float3(0, 1, 0); }
        float3 side = normalize(cross(F, U));
        float3 up = cross(side, F);
        float d = max(dot(F, D), 1e-4);
        float farP = light.params.z * kLightReachFactor;   // tak daleko sięga kostka cieni
        float nearP = kPointShadowNear;
        projCoords = float3(dot(side, D) / d * 0.5 + 0.5, -dot(up, D) / d * 0.5 + 0.5,
                            farP / (farP - nearP) - farP * nearP / ((farP - nearP) * d));
    }
    else
    {
        // Przeliczenie pozycji świata piksela na przestrzeń projekcji światła (Light Space)
        float4 shadowPos = mul(lightMatrix, float4(samplePos, 1.0));
        projCoords = shadowPos.xyz / shadowPos.w; // Dzielenie przez w (perspektywa)
        // Transformacja współrzędnych NDC [-1.0, 1.0] na zakres tekstury [0.0, 1.0]
        projCoords.xy = projCoords.xy * 0.5 + 0.5;
    }

    // Obsługa punktów leżących poza stożkiem widoczności światła (brak cieniowania)
    if (projCoords.z > 1.0) return 1.0;
    if (projCoords.x < 0.0 || projCoords.x > 1.0 || projCoords.y < 0.0 || projCoords.y > 1.0) return 1.0;

    float shadow = 0.0;
    float totalWeight = 0.0;
    float2 texelSize = 1.0 / float2(shadowWidth, shadowHeight);
    float filterRadius = 1.0;   // odstęp próbek w tekselach (sampler sprzętowo uśrednia jeszcze 2x2)
    const bool localLight = light.direction.w != 1.0;
    if (localLight)
    {
        // 0 przy źródle, 1 tam, gdzie światło gaśnie (params.z * kLightReachFactor).
        float rangeFrac = saturate(length(light.position.xyz - worldPos) / max(light.params.z * kLightReachFactor, 0.001));
        filterRadius = lerp(0.75, 2.0, rangeFrac);
    }
    float layer;
    float2 uv = projCoords.xy;
    float2 uvMin = float2(0.0, 0.0);
    float2 uvMax = float2(1.0, 1.0);

    if (light.direction.w == 1.0)
    {
        // Słońce: każda kaskada ma własną warstwę (position.w = pierwsza warstwa).
        layer = light.position.w + cascadeIndex;
    }
    else
    {
        // Światło lokalne: ćwiartka atlasu (params.w = numer ćwiartki 0..3: kolumna = slot % 2, wiersz = slot / 2).
        layer = light.position.w;
        uint slot = (uint)round(light.params.w);
        float2 atlasOrigin = float2(float(slot % 2u), float(slot / 2u)) * 0.5;
        float2 tileOrigin = atlasOrigin;
        float tileSize = 0.5;
        if (light.direction.w == 2.0)
        {
            // Punktowe: ćwiartka podzielona na kafelki 3x2 - po jednym na ścianę kostki.
            tileSize = 0.5 / 3.0;
            tileOrigin = atlasOrigin + float2(float(cubeFace % 3u), float(cubeFace / 3u)) * tileSize;
        }
        uv = tileOrigin + projCoords.xy * tileSize;
        // Próbki PCF nie mogą wyjść poza swój kafelek (tam jest cień innego światła albo innej ściany).
        uvMin = tileOrigin + texelSize;
        uvMax = tileOrigin + tileSize - texelSize;
    }

    if (shadowFilterQuality == 0u)
    {
        // Niskie: jedna próbka - twarda krawędź, najmniejszy koszt.
        shadow = shadowMaps.SampleCmpLevelZero(
            shadowSampler, float3(clamp(uv, uvMin, uvMax), layer), projCoords.z - bias);
        totalWeight = 1.0;
    }
    else if ((shadowFilterQuality >= 2u && highQuality) || localLight)
    {
        // Wysokie, bliska kaskada słońca: 3x3 próbki z wagami namiotu (1-2-1) - najmiększa krawędź
        // tam, gdzie kamera widzi cień z bliska. Pozostałe kaskady nie potrzebują tylu próbek.
        // Światła lokalne zawsze tu trafiają: szeroki rozstaw (daleko od źródła) przy 4 próbkach dawałby
        // kilka poprzesuwanych kopii cienia zamiast miękkiej krawędzi.
        for (int x = -1; x <= 1; ++x)
        {
            for (int y = -1; y <= 1; ++y)
            {
                const float2 offset = float2(x, y) * texelSize * filterRadius;
                const float weight = (2.0 - abs((float)x)) * (2.0 - abs((float)y));
                shadow += shadowMaps.SampleCmpLevelZero(
                    shadowSampler, float3(clamp(uv + offset, uvMin, uvMax), layer), projCoords.z - bias) * weight;
                totalWeight += weight;
            }
        }
    }
    else
    {
        // Średnie (wszystko) i Wysokie (dalsze kaskady, światła lokalne): 4 próbki w ±0,5 teksela.
        // Każda próbka bilinearna miesza 2x2 teksele, razem wychodzi namiot 3x3 za cenę 4 odczytów.
        static const float2 corners[4] = {float2(-0.5, -0.5), float2(0.5, -0.5), float2(-0.5, 0.5), float2(0.5, 0.5)};
        for (int i = 0; i < 4; ++i)
        {
            const float2 offset = corners[i] * texelSize * filterRadius;
            shadow += shadowMaps.SampleCmpLevelZero(
                shadowSampler, float3(clamp(uv + offset, uvMin, uvMax), layer), projCoords.z - bias);
            totalWeight += 1.0;
        }
    }
    return shadow / max(totalWeight, 0.0001);
}

float sampleShadowPcf(Texture2DArray<float> shadowMaps,
                      SamplerComparisonState shadowSampler,
                      LightData light,
                      float3 worldPos,
                      float3 N)
{
    // Światło bez przydzielonej mapy cieni (za daleko lub poza limitem świateł z cieniem) - oświetla bez cienia.
    if (light.position.w < 0.0) return 1.0;

    uint cascadeIndex = 0u;
    // params.w: dla słońca liczba kaskad, dla świateł lokalnych numer ćwiartki atlasu (kaskada zawsze jedna).
    uint cascadeCount = (light.direction.w == 1.0) ? max(1u, (uint)round(light.params.w)) : 1u;
    float viewDepth = abs(mul(view, float4(worldPos, 1.0)).z);

    if (light.direction.w == 1.0 && directionalShadowCascadeCount > 1u)
    {
        cascadeCount = min(cascadeCount, directionalShadowCascadeCount);
        [unroll]
        for (uint i = 0u; i + 1u < 4u; ++i)
        {
            if (i + 1u >= cascadeCount) break;
            cascadeIndex += (viewDepth > directionalShadowSplits[i]) ? 1u : 0u;
        }
        cascadeIndex = min(cascadeIndex, cascadeCount - 1u);
    }

    // Liczba próbek zależy od shadowFilterQuality (preset jakości cieni).
    const bool highQuality = light.direction.w == 1.0 && cascadeIndex == 0u;
    float shadow = sampleShadowCascade(
        shadowMaps, shadowSampler, light, worldPos, N, cascadeIndex, highQuality);

    // Mieszanie ostatnich 10% kaskady usuwa widoczne przeskoki rozdzielczości.
    if (light.direction.w == 1.0 && cascadeIndex + 1u < cascadeCount)
    {
        float splitNear = cascadeIndex == 0u ? 0.0 : directionalShadowSplits[cascadeIndex - 1u];
        float splitFar = directionalShadowSplits[cascadeIndex];
        float blendStart = lerp(splitNear, splitFar, 0.9);
        float blend = saturate((viewDepth - blendStart) / max(splitFar - blendStart, 0.0001));
        if (blend > 0.0)
        {
            // Mieszanie z dalszą kaskadą: tańszy wariant próbkowania.
            float nextShadow = sampleShadowCascade(
                shadowMaps, shadowSampler, light, worldPos, N, cascadeIndex + 1u, false);
            shadow = lerp(shadow, nextShadow, blend);
        }
    }

    // Koniec zasięgu cieni słońca: ostatnie 15% zasięgu łagodnie przechodzi w brak cienia
    // (zamiast ostrej granicy, za którą cienie nagle znikają). Przy horyzoncie (0..~5°) cienie zanikają.
    if (light.direction.w == 1.0)
    {
        // params.z == 0: gra bez horyzontu (kosmos, Renderer::setSunHorizonEnabled(false)) - bez zanikania.
        float horizon = light.params.z > 0.5 ? saturate(normalize(light.direction.xyz).y * 12.0) : 1.0;
        shadow = lerp(1.0, shadow, horizon);
        float shadowEnd = directionalShadowSplits[min(cascadeCount, directionalShadowCascadeCount) - 1u];
        float fade = saturate((viewDepth - shadowEnd * 0.85) / max(shadowEnd * 0.15, 0.001));
        shadow = lerp(shadow, 1.0, fade);
    }

    // Światło lokalne: cień pełny prawie do końca zasięgu, w ostatnich 20% płynnie zanika - razem ze światłem
    // (light_eval.hlsl), zamiast urwać się na krawędzi mapy cieni.
    if (light.direction.w != 1.0)
    {
        float rangeFrac = saturate(length(light.position.xyz - worldPos) / max(light.params.z * kLightReachFactor, 0.001));
        shadow = lerp(shadow, 1.0, smoothstep(0.8, 1.0, rangeFrac));
        // Siła cienia 0..1: światło właśnie dostało albo oddaje miejsce w atlasie (assignShadowSlots) - cień
        // pojawia się i znika płynnie. Dla świateł lokalnych macierz lightViewProj[1] jest wolna.
        shadow = lerp(1.0, shadow, saturate(light.lightViewProj[1][0][0]));
    }

    return shadow;
}

#endif
