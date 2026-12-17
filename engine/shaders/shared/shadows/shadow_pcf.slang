// Cienie z map cieni - punkt wejścia dla oświetlenia (surface_lighting, sun_shadow): wybór kaskady słońca,
// mieszanie kaskad i płynne zanikanie cienia. Części:
//   shared/shadows/shadow_projection.slang - normal offset, bias, rzut na mapę (kaskada / reflektor / kostka), kafelek atlasu,
//   shared/shadows/shadow_filter.slang     - filtr PCF (1, 4 albo 9 próbek).
import shared.lighting.light_types;
import shared.frame.globals;
import shared.shadows.shadow_projection;
import shared.shadows.shadow_filter;

/**
 * @brief Cień jednej kaskady (albo mapy światła lokalnego) z filtrowaniem PCF.
 *
 * Rzut punktu na mapę liczy projectShadow, testy głębokości - filterShadow. Szerszy filtr (9 próbek):
 * bliska kaskada słońca przy jakości 2 i zawsze światła lokalne, których rozstaw próbek rośnie z odległością
 * od źródła (cień przy ognisku ostry, dalej miękki jak półcień od dużego płomienia).
 *
 * @param shadowMaps Tablica tekstur map cieni 2D (Texture2DArray).
 * @param shadowSampler Sampler porównujący (zwraca 1.0 jeśli punkt jest oświetlony, 0.0 jeśli w cieniu).
 * @param light Struktura danych źródła światła rzucającego cień.
 * @param worldPos Pozycja świata aktualnie cieniowanego piksela.
 * @param N Wektor normalny powierzchni w tym punkcie.
 * @param cascadeIndex Kaskada słońca (dla świateł lokalnych 0).
 * @param highQuality Bliska kaskada słońca - przy jakości 2 dostaje 9 próbek.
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
    const ShadowLookup lookup = projectShadow(light, worldPos, N, cascadeIndex);
    // Obsługa punktów leżących poza stożkiem widoczności światła (brak cieniowania)
    if (!lookup.inside) return 1.0;
    const bool wideKernel = (shadowFilterQuality >= 2u && highQuality) || light.direction.w != 1.0;
    return filterShadow(shadowMaps, shadowSampler, lookup, wideKernel);
}

/**
 * @brief Cień światła w punkcie: wybiera kaskadę słońca po głębokości widoku, miesza ostatnie 10% kaskady
 * z następną i płynnie wygasza cień (horyzont i koniec zasięgu słońca, koniec zasięgu i siła slotu atlasu
 * światła lokalnego).
 * @return Współczynnik oświetlenia 0..1 (1 - bez cienia).
 */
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
        float horizon = light.params.z > 0.5 ? saturate(light.direction.y * 12.0) : 1.0;
        shadow = lerp(1.0, shadow, horizon);
        float shadowEnd = directionalShadowSplits[min(cascadeCount, directionalShadowCascadeCount) - 1u];
        float fade = saturate((viewDepth - shadowEnd * 0.85) / max(shadowEnd * 0.15, 0.001));
        shadow = lerp(shadow, 1.0, fade);
    }

    // Światło lokalne: cień pełny prawie do końca zasięgu, w ostatnich 20% płynnie zanika - razem ze światłem
    // (light_eval.slang), zamiast urwać się na krawędzi mapy cieni.
    if (light.direction.w != 1.0)
    {
        float rangeFrac = shadowRangeFraction(light, worldPos);
        shadow = lerp(shadow, 1.0, smoothstep(0.8, 1.0, rangeFrac));
        // Siła cienia 0..1: światło właśnie dostało albo oddaje miejsce w atlasie (assignShadowSlots) - cień
        // pojawia się i znika płynnie. Dla świateł lokalnych macierz lightViewProj[1] jest wolna.
        shadow = lerp(1.0, shadow, saturate(light.lightViewProj[1][0][0]));
    }

    return shadow;
}
