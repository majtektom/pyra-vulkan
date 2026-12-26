import shared.lighting.pbr;
import shared.lighting.light_types;
import shared.frame.scene_lights;

/**
 * @brief Światło lokalne (punktowe albo reflektor) w punkcie: kierunek do lampy i jasność z zasięgiem i stożkiem.
 * Dla pętli po samych lampach (od directionalLightCount - woda) - bez sprawdzania typu kierunkowego.
 */
void unpackLocalLight(uint lightIndex, float3 worldPos, out float3 L, out float3 radiance)
{
    const float3 toLight = sceneLights[lightIndex].position.xyz - worldPos;   // od punktu do źródła światła
    const float distSquared = dot(toLight, toLight);
    L = toLight * rsqrt(max(distSquared, 1e-12));

    // Tłumienie odległości (Attenuation): 1 / (1 + (d/range)^2) - na odległości range (params.z) połowa jasności,
    // razy "okno" (1 - (d/R)^4)^2, które płynnie sprowadza światło do zera na R = range * kLightReachFactor.
    // Tak daleko sięga też mapa cieni - bez okna światło świeciło dalej niż cienie i te urywały się
    // ostrą krawędzią. Wystarczą kwadraty odległości, bez pierwiastka.
    const float range = max(sceneLights[lightIndex].params.z, 0.001);
    const float x2 = distSquared / (range * range);
    const float reach2 = x2 * (1.0 / (kLightReachFactor * kLightReachFactor));
    const float window = saturate(1.0 - reach2 * reach2);
    float attenuation = window * window / (1.0 + x2);

    // Reflektor (Spot): iloczyn skalarny (-L i kierunek) wyznacza kąt między kierunkiem reflektora a wektorem do punktu;
    // smoothstep gładko gasi jasność między kątem wewnętrznym (params.x) a zewnętrznym (params.y).
    if (attenuation > 0.0 && uint(sceneLights[lightIndex].direction.w) == 3u)
    {
        const float2 cone = sceneLights[lightIndex].params.xy;
        attenuation *= smoothstep(cone.y, cone.x, dot(-L, sceneLights[lightIndex].direction.xyz));
    }

    // Barwa na końcu: czytana wcześniej zajmowałaby rejestry przez cały rachunek odległości.
    const float4 color = sceneLights[lightIndex].color;
    radiance = color.rgb * (color.w * attenuation);
}

/**
 * @brief Dekoduje dane światła i oblicza wektor kierunku padania (L) oraz natężenie (radiance) w danym punkcie sceny.
 * 
 * Funkcja wspiera trzy typy źródeł światła na podstawie pola `direction.w`:
 * 1. Światło kierunkowe (Directional, 1u): Promienie równoległe (brak tłumienia odległością).
 * 2. Światło punktowe (Point, 2u): Promienie rozchodzące się sferycznie z punktu, podlegające tłumieniu kwadratowemu.
 * 3. Światło reflektora (Spot, 3u): Podobne do punktowego, ale ograniczone stożkiem (funkcja smoothstep dla wygładzenia krawędzi stożka).
 * 
 * @param lightIndex Numer światła w sceneLights. Pola czytamy z bufora dopiero tam, gdzie są potrzebne: kopia całego światła (cztery
 *        macierze!) zajęłaby rejestry i Intel liczyłby 8 pikseli naraz zamiast 16.
 * @param worldPos Pozycja świata aktualnie cieniowanego piksela.
 * @param L (wyjście) Wektor jednostkowy skierowany do źródła światła.
 * @param radiance (wyjście) Kolor i natężenie światła docierające do piksela.
 * @param valid (wyjście) Czy światło jest prawidłowego typu (1 = tak, 0 = nie).
 */
void unpackDirectLight(uint lightIndex, float3 worldPos, out float3 L, out float3 radiance, out uint valid)
{
    const uint ltype = uint(sceneLights[lightIndex].direction.w);    // typ światła
    valid = 1u;

    // --- 1. Światło kierunkowe ---
    if (ltype == 1u)
    {
        L = sceneLights[lightIndex].direction.xyz;   // jednostkowy - normalizuje go setLights na CPU
        radiance = sceneLights[lightIndex].color.rgb * sceneLights[lightIndex].color.w;
        return;
    }

    // --- 2. Światło punktowe lub reflektor ---
    if (ltype == 2u || ltype == 3u)
    {
        unpackLocalLight(lightIndex, worldPos, L, radiance);
        return;
    }

    valid = 0u;
    L = float3(0.0, 0.0, 0.0);
    radiance = float3(0.0, 0.0, 0.0);
}
