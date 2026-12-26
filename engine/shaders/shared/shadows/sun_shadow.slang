// =====================================================================================
// Cień słońca w punkcie powierzchni - jedno miejsce dla trybu "bez oświetlenia" (shadeSurface) i podglądu
// "cień słońca" (surface_debug.slang): maska cieni RT, gdy jest ważna, inaczej mapa cieni (kaskady).
// =====================================================================================

import shared.frame.globals;
import shared.material.surface;
import shared.shadows.shadow_pcf;
import shared.raytracing.rt_lighting;
import shared.lighting.light_types;
import shared.frame.scene_lights;

// Cień słońca (światło 0) w punkcie powierzchni: bit maski RT albo mapa cieni; 1 - bez słońca / bez cieni.
float sunShadow(SurfaceData s, Texture2DArray<float> shadowMap, SamplerComparisonState shadowCmp, float3 N)
{
    if (directionalLightCount == 0u) return 1.0;
    if (rtShadowsValid(s)) return rtShadowValue(s, 0u);   // słońce jest pierwsze na każdej liście świateł
    if (shadowsEnabled == 0u) return 1.0;
    return sampleSunShadow(shadowMap, shadowCmp, 0u, s.worldPos, N);
}

// Cienie z map cieni dla jednego punktu: słońce i lampy z miejsc 0..3 atlasu (więcej lamp naraz cienia nie ma). 1 - bez cienia.
struct PointShadows
{
    float sun;
    uint lamps;   // cztery cienie po 8 bitów (miejsce 0 - najniższe): przez całe oświetlenie przechodzi jedna liczba zamiast czterech
};

// Punkt bez żadnego cienia (cienie wyłączone albo liczone promieniami RT).
PointShadows noShadows()
{
    PointShadows r;
    r.sun = 1.0;
    r.lamps = 0xFFFFFFFFu;
    return r;
}

/**
 * @brief Wszystkie cienie punktu, liczone PRZED oświetleniem (argument shadeSurface), a nie w pętli po światłach.
 *
 * Kaskady, rzut na ścianę kostki i 9 próbek filtra potrzebują wielu rejestrów, a w pętli zajmują je już materiał i suma świateł -
 * Intel liczyłby wtedy 8 pikseli naraz zamiast 16. Deferred woła to zaraz po odczycie normalnej i głębokości.
 * Światło, które nie dociera do punktu albo pada od tyłu, nie czyta mapy (pętla i tak je pominie).
 * @param allSides Licz też światło padające od tyłu (rozpraszanie podpowierzchniowe, tafla wody).
 */
PointShadows shadowsForLighting(Texture2DArray<float> shadowMap, SamplerComparisonState shadowCmp, float3 worldPos, float3 N, bool allSides)
{
    PointShadows r = noShadows();
    if (shadowsEnabled == 0u) return r;
    // Mapę cieni ma tylko światło kierunkowe 0 (assignShadowSlots w renderer_shadow_pass.cpp).
    if (directionalLightCount > 0u && (allSides || dot(N, sceneLights[0].direction.xyz) > 0.0))
        r.sun = sampleSunShadow(shadowMap, shadowCmp, 0u, worldPos, N);
    const uint4 lights = uint4(shadowedLight0, shadowedLight1, shadowedLight2, shadowedLight3);
    // Najpierw sam test kul zasięgu z UBO: większość punktów nie leży przy żadnej lampie i na tym kończy.
    uint reached = 0u;
    [unroll] for (uint i = 0u; i < 4u; ++i)
    {
        const float3 toLight = shadowedLightSpheres[i].xyz - worldPos;
        if (dot(toLight, toLight) < shadowedLightSpheres[i].w && (allSides || dot(N, toLight) > 0.0)) reached |= 1u << i;
    }
    if (reached == 0u) return r;
    // [loop]: rozwinięta pętla to cztery kopie całego filtra - za duży shader (Intel wraca wtedy do 8 pikseli naraz).
    [loop] for (uint slot = 0u; slot < 4u; ++slot)
    {
        if ((reached & (1u << slot)) != 0u)
        {
            // Zostawia bity innych miejsc, a w swoje wpisuje cień (1 w nim to 255).
            const uint shade = uint(sampleLocalShadow(shadowMap, shadowCmp, lights[slot], worldPos, N) * 255.0 + 0.5);
            r.lamps ^= (255u - min(shade, 255u)) << (slot * 8u);
        }
    }
    return r;
}

// Cień światła lokalnego lightIndex z policzonych wcześniej (1 - światło bez mapy cieni). Same porównania z listą z UBO, bez odczytu bufora świateł.
float shadowOfLamp(uint lampShadows, uint lightIndex)
{
    uint shift = 32u;
    if (lightIndex == shadowedLight0) shift = 0u;
    if (lightIndex == shadowedLight1) shift = 8u;
    if (lightIndex == shadowedLight2) shift = 16u;
    if (lightIndex == shadowedLight3) shift = 24u;
    if (shift == 32u) return 1.0;
    return float((lampShadows >> shift) & 255u) * (1.0 / 255.0);
}

// Cień dowolnego światła: słońce (światło 0, gdy są światła kierunkowe) albo lampa.
float shadowOfLight(PointShadows shadows, uint lightIndex)
{
    if (lightIndex == 0u && directionalLightCount > 0u) return shadows.sun;
    return shadowOfLamp(shadows.lamps, lightIndex);
}
