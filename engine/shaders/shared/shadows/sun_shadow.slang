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
    return sampleShadowPcf(shadowMap, shadowCmp, sceneLights[0], s.worldPos, N);
}
