// =====================================================================================
// Podglądy danych (panel F6, Renderer::setDebugView, ENGINE_DEBUG_VIEW=<numer>) - numery kDebug* w globals.slang
// = RenderDebugView w engine/render/renderer.h. Zamiast oświetlonego obrazu powierzchnia pokazuje jedną swoją
// wielkość. Woła je shadeSurface (surface_lighting.slang), więc działają tak samo dla G-Buffera (deferred) i obiektów
// forward (szkło, woda). Nowy podgląd = wartość enum (renderer.h), stała kDebug* w globals.slang, gałąź w
// surfaceDebugColor i nazwa w renderDebugViewName.
// =====================================================================================

import shared.frame.globals;
import shared.material.surface;
import shared.shadows.sun_shadow;
import shared.lighting.light_types;
import shared.frame.environment_map;
import shared.frame.debug_views;
import shared.frame.shader_variant;

// Czy bieżący podgląd zastępuje kolor powierzchni (wtedy bez mgły i atmosfery).
bool surfaceDebugViewActive()
{
    return kRareLightingModes && debugView != 0u && debugView <= kDebugLastSurfaceView;
}

// Wartość 0..1 jako szarość, której JASNOŚĆ NA EKRANIE odpowiada liczbie (swapchain sRGB rozjaśnia ciemne
// wartości liniowe - potęga 2,2 to znosi): chropowatość 0,5 wygląda jak szarość 50%.
float3 debugScalar(float v)
{
    return pow(saturate(v), 2.2).xxx;
}

// Barwa kaskady cieni słońca: czerwona, zielona, niebieska, żółta; poza zasięgiem cieni - szara.
float3 cascadeColor(float3 worldPos)
{
    const float viewDepth = abs(mul(view, float4(worldPos, 1.0)).z);
    const uint count = max(1u, directionalShadowCascadeCount);
    if (shadowsEnabled == 0u || viewDepth > directionalShadowSplits[count - 1u]) return float3(0.25, 0.25, 0.25);
    uint index = 0u;
    [unroll]
    for (uint i = 0u; i + 1u < 4u; ++i)
    {
        if (i + 1u >= count) break;
        index += (viewDepth > directionalShadowSplits[i]) ? 1u : 0u;
    }
    const float3 colors[4] = {float3(1.0, 0.25, 0.25), float3(0.25, 1.0, 0.25), float3(0.3, 0.45, 1.0), float3(1.0, 1.0, 0.25)};
    return colors[min(index, 3u)];
}

// Kolor podglądu danej powierzchni (debugView 1..12 poza "samym światłem", które liczy shadeSurface).
float3 surfaceDebugColor(SurfaceData s, Texture2DArray<float> shadowMap, SamplerComparisonState shadowCmp)
{
    if (debugView == kDebugAlbedo) return s.albedo;
    if (debugView == kDebugNormals) return pow(saturate(s.normal * 0.5 + 0.5), 2.2);   // x czerwień, y zieleń, z błękit
    if (debugView == kDebugDepth)
    {
        // Odległość od kamery (pierwiastek - więcej odcieni blisko): blisko biało, ciemno przy końcu zasięgu cieni słońca (tyle
        // gra uważa za "bliską okolicę"; bez cieni - daleka płaszczyzna). Ciemne linie co podwojenie odległości
        // (1, 2, 4, 8... jednostek) - widać kolejne odległości także dalej, gdzie szarość już się nie zmienia.
        const float d = distance(cameraPos.xyz, s.worldPos);
        const uint count = max(1u, directionalShadowCascadeCount);
        const float range = shadowsEnabled != 0u ? max(directionalShadowSplits[count - 1u], 10.0) : max(clusterFar, 10.0);
        const float octave = log2(1.0 + d);
        const float grey = 1.0 - 0.9 * sqrt(saturate(d / range));
        const float contour = 1.0 - 0.6 * saturate(1.0 - abs(frac(octave) - 0.5) * 2.0 / max(fwidth(octave) * 1.5, 1e-4));
        return debugScalar(grey * contour);
    }
    if (debugView == kDebugRoughness) return debugScalar(s.roughness);
    if (debugView == kDebugMetallic) return debugScalar(s.metallic);
    if (debugView == kDebugOcclusion) return debugScalar(s.ao);   // AO materiału razy GTAO (deferred mnoży przed)
    if (debugView == kDebugEmission) return s.emissive;
    if (debugView == kDebugClearcoat) return debugScalar(s.clearcoat);
    if (debugView == kDebugSunShadow)
    {
        return debugScalar(sunShadow(s, shadowMap, shadowCmp, s.normal));
    }
    if (debugView == kDebugOverdraw) return float3(0.0, 0.0, 0.0);   // licznik ma tylko G-Buffer (deferred.slang)
    if (debugView == kDebugCascades)
    {
        // Barwa kaskady na szarości albedo - widać, który obiekt leży w której kaskadzie.
        const float grey = 0.35 + 0.65 * dot(s.albedo, float3(0.2126, 0.7152, 0.0722));
        return cascadeColor(s.worldPos) * grey;
    }
    // kDebugReflections: każda powierzchnia jak lustro - widać samą mapę otoczenia (czy niebo trafiło do niej
    // we właściwych kierunkach).
    const float3 V = normalize(cameraPos.xyz - s.worldPos);
    return environmentMap.SampleLevel(environmentSampler, reflect(-V, s.normal), 0.0).rgb;
}
