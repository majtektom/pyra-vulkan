// Cienie z map cieni - punkt wejścia dla oświetlenia (surface_lighting, sun_shadow): wybór kaskady słońca,
// mieszanie kaskad i płynne zanikanie cienia. Części:
//   shared/shadows/shadow_projection.slang - normal offset, bias, rzut na mapę (kaskada / reflektor / kostka), kafelek atlasu,
//   shared/shadows/shadow_filter.slang     - filtr PCF (1, 4 albo 9 próbek).
import shared.lighting.light_types;
import shared.frame.globals;
import shared.shadows.shadow_projection;
import shared.shadows.shadow_filter;
import shared.frame.scene_lights;

/**
 * @brief Cień słońca w punkcie: wybiera kaskadę po głębokości widoku, miesza ostatnie 10% kaskady z następną i płynnie
 * wygasza cień (przy horyzoncie i na końcu zasięgu).
 *
 * @param shadowMaps Tablica tekstur map cieni 2D (Texture2DArray).
 * @param shadowSampler Sampler porównujący (zwraca 1.0 jeśli punkt jest oświetlony, 0.0 jeśli w cieniu).
 * @param lightIndex Numer słońca w sceneLights (światło kierunkowe).
 * @param worldPos Pozycja świata aktualnie cieniowanego piksela.
 * @param N Wektor normalny powierzchni w tym punkcie.
 * @return Współczynnik oświetlenia (1.0 = brak cienia, 0.0 = pełny cień, wartości pośrednie = półcień).
 */
float sampleSunShadow(Texture2DArray<float> shadowMaps, SamplerComparisonState shadowSampler, uint lightIndex, float3 worldPos, float3 N)
{
    // Światło bez mapy cieni (poza limitem) - oświetla bez cienia.
    if (sceneLights[lightIndex].position.w < 0.0) return 1.0;

    // params.w: liczba kaskad tego światła.
    const uint cascadeCount = min(max(1u, (uint)round(sceneLights[lightIndex].params.w)), max(directionalShadowCascadeCount, 1u));
    const float viewDepth = abs(mul(view, float4(worldPos, 1.0)).z);
    const float shadowEnd = directionalShadowSplits[cascadeCount - 1u];
    // Za końcem zasięgu cienia nie ma - bez żadnej próbki.
    if (viewDepth >= shadowEnd) return 1.0;

    uint cascadeIndex = 0u;
    [unroll]
    for (uint i = 0u; i < 3u; ++i)
        cascadeIndex += (i + 1u < cascadeCount && viewDepth > directionalShadowSplits[i]) ? 1u : 0u;

    // Liczba próbek zależy od shadowFilterQuality (preset jakości cieni): 9 tylko w bliskiej kaskadzie przy jakości 2.
    float shadow = 1.0;
    ShadowLookup lookup = projectSunShadow(lightIndex, worldPos, N, cascadeIndex);
    if (lookup.inside)
        shadow = filterShadow(shadowMaps, shadowSampler, lookup, shadowFilterQuality >= 2u && cascadeIndex == 0u);

    // Mieszanie ostatnich 10% kaskady usuwa widoczne przeskoki rozdzielczości.
    if (cascadeIndex + 1u < cascadeCount)
    {
        const float splitNear = cascadeIndex == 0u ? 0.0 : directionalShadowSplits[cascadeIndex - 1u];
        const float splitFar = directionalShadowSplits[cascadeIndex];
        const float blendStart = lerp(splitNear, splitFar, 0.9);
        const float blend = saturate((viewDepth - blendStart) / max(splitFar - blendStart, 0.0001));
        if (blend > 0.0)
        {
            // Dalsza kaskada: tańszy wariant próbkowania.
            lookup = projectSunShadow(lightIndex, worldPos, N, cascadeIndex + 1u);
            float nextShadow = 1.0;
            if (lookup.inside)
                nextShadow = filterShadow(shadowMaps, shadowSampler, lookup, false);
            shadow = lerp(shadow, nextShadow, blend);
        }
    }

    // Przy horyzoncie (0..~5°) cienie zanikają; params.z == 0: gra bez horyzontu (kosmos,
    // Renderer::setSunHorizonEnabled(false)) - bez zanikania.
    const float horizon = sceneLights[lightIndex].params.z > 0.5 ? saturate(sceneLights[lightIndex].direction.y * 12.0) : 1.0;
    // Ostatnie 15% zasięgu łagodnie przechodzi w brak cienia (zamiast ostrej granicy, za którą cienie nagle znikają).
    const float fade = saturate((viewDepth - shadowEnd * 0.85) / max(shadowEnd * 0.15, 0.001));
    return lerp(1.0, shadow, horizon * (1.0 - fade));
}

/**
 * @brief Cień światła lokalnego (reflektor, punktowe) z jego kafelka atlasu: zawsze szeroki filtr, którego rozstaw rośnie
 * z odległością od źródła (cień przy ognisku ostry, dalej miękki jak półcień od dużego płomienia).
 */
float sampleLocalShadow(Texture2DArray<float> shadowMaps, SamplerComparisonState shadowSampler, uint lightIndex, float3 worldPos, float3 N)
{
    // Światło bez przydzielonej mapy cieni (za daleko lub poza limitem świateł z cieniem) - oświetla bez cienia.
    if (sceneLights[lightIndex].position.w < 0.0) return 1.0;
    const ShadowLookup lookup = projectLocalShadow(lightIndex, worldPos, N);
    if (!lookup.inside) return 1.0;
    float shadow = filterShadow(shadowMaps, shadowSampler, lookup, true);

    // Cień pełny prawie do końca zasięgu, w ostatnich 20% płynnie zanika - razem ze światłem
    // (light_eval.slang), zamiast urwać się na krawędzi mapy cieni.
    shadow = lerp(shadow, 1.0, smoothstep(0.8, 1.0, shadowRangeFraction(lightIndex, worldPos)));
    // Siła cienia 0..1: światło właśnie dostało albo oddaje miejsce w atlasie (assignShadowSlots) - cień
    // pojawia się i znika płynnie. Dla świateł lokalnych macierz lightViewProj[1] jest wolna.
    return lerp(1.0, shadow, saturate(sceneLights[lightIndex].lightViewProj[1][0][0]));
}
