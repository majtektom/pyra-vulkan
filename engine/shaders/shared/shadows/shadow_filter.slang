// Filtr PCF (Percentage Closer Filtering): kilka testów głębokości wokół punktu z ShadowLookup
// (shared/shadows/shadow_projection.slang) i ich średnia ważona - wygładza schodkowane krawędzie cieni.
import shared.shadows.shadow_projection;
import shared.frame.globals;

/**
 * @brief Jeden test głębokości w punkcie przesuniętym o offset (UV), przycięty do kafelka atlasu.
 *
 * Sprzętowy sampler porównujący (SamplerComparisonState) z filtrem liniowym sam miesza 2x2 teksele,
 * więc jedna próbka to już mały filtr. Zwraca 1 - oświetlony, 0 - w cieniu.
 */
float shadowTap(Texture2DArray<float> shadowMaps, SamplerComparisonState shadowSampler,
                ShadowLookup lookup, float2 offset)
{
    return shadowMaps.SampleCmpLevelZero(
        shadowSampler, float3(clamp(lookup.uv + offset, lookup.uvMin, lookup.uvMax), lookup.layer), lookup.depth);
}

/**
 * @brief Uśrednia testy głębokości wokół punktu. Liczba próbek zależy od shadowFilterQuality (preset jakości):
 *   0 - 1 próbka (twarda krawędź),
 *   1 - 4 próbki w ±0,5 teksela = filtr namiotowy 3x3 teksele,
 *   wideKernel - 9 próbek z wagami namiotu 1-2-1 (bliska kaskada słońca przy jakości 2, światła lokalne).
 * Rozstaw próbek: lookup.filterRadius tekseli.
 * @return Współczynnik oświetlenia 0..1.
 */
float filterShadow(Texture2DArray<float> shadowMaps, SamplerComparisonState shadowSampler,
                   ShadowLookup lookup, bool wideKernel)
{
    float shadow = 0.0;
    float totalWeight = 0.0;

    if (shadowFilterQuality == 0u)
    {
        // Niskie: jedna próbka - twarda krawędź, najmniejszy koszt.
        shadow = shadowTap(shadowMaps, shadowSampler, lookup, float2(0.0, 0.0));
        totalWeight = 1.0;
    }
    else if (wideKernel)
    {
        // 3x3 próbki z wagami namiotu (1-2-1) - najmiększa krawędź tam, gdzie kamera widzi cień z bliska.
        // Światła lokalne zawsze tu trafiają: szeroki rozstaw (daleko od źródła) przy 4 próbkach dawałby
        // kilka poprzesuwanych kopii cienia zamiast miękkiej krawędzi.
        for (int x = -1; x <= 1; ++x)
        {
            for (int y = -1; y <= 1; ++y)
            {
                const float2 offset = float2(x, y) * lookup.texelSize * lookup.filterRadius;
                const float weight = (2.0 - abs((float)x)) * (2.0 - abs((float)y));
                shadow += shadowTap(shadowMaps, shadowSampler, lookup, offset) * weight;
                totalWeight += weight;
            }
        }
    }
    else
    {
        // Średnie (wszystko) i Wysokie (dalsze kaskady): 4 próbki w ±0,5 teksela.
        // Każda próbka bilinearna miesza 2x2 teksele, razem wychodzi namiot 3x3 za cenę 4 odczytów.
        static const float2 corners[4] = {float2(-0.5, -0.5), float2(0.5, -0.5), float2(-0.5, 0.5), float2(0.5, 0.5)};
        for (int i = 0; i < 4; ++i)
        {
            const float2 offset = corners[i] * lookup.texelSize * lookup.filterRadius;
            shadow += shadowTap(shadowMaps, shadowSampler, lookup, offset);
            totalWeight += 1.0;
        }
    }
    return shadow / max(totalWeight, 0.0001);
}
