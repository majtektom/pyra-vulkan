// =====================================================================================
// JEDNO miejsce oświetlenia sceny. Używają go:
//   - przebieg deferred - cała scena nieprzezroczysta (budynki, modele, teren),
//   - shadery forward - obiekty przezroczyste (materiał domyślny z alfą, roślinność) i woda.
// Nowy efekt (rodzaj światła, cienie, mgła, pogoda) dopisany tutaj działa od razu w całej scenie.
//
// Ten plik to orkiestracja: pętla po światłach (PBR + cienie + warstwy materiału) i złożenie wyniku. Części mają
// własne moduły (import nie przechodzi dalej - shader wołający ich funkcje importuje je sam):
//   environment_lighting.slang - odbicia otoczenia i światło nieba (environmentSpecular, ambientLight),
//   layer_brdf.slang           - opalizacja i meszek tkaniny,
//   sun_shadow.slang           - cień słońca (tryb bez oświetlenia, podgląd),
//   surface_debug.slang        - podglądy danych z panelu F6.
// =====================================================================================

import shared.frame.globals;
import shared.material.surface;
import shared.lighting.light_eval;
import shared.shadows.shadow_pcf;
import shared.lighting.fog_of_war;
import shared.lighting.light_clusters;
import shared.raytracing.rt_lighting;     // cienie i światło otoczenia ze śledzenia promieni (deferred)
import shared.lighting.pbr;
import shared.lighting.light_types;
import shared.lighting.environment_lighting;
import shared.lighting.layer_brdf;
import shared.shadows.sun_shadow;
import shared.lighting.surface_debug;
import shared.frame.bindless;
import shared.frame.shadow_map;
import shared.frame.scene_lights;
import shared.frame.debug_views;
import shared.frame.shader_variant;

// Światło padające na powierzchnię: wszystkie źródła (PBR Cook-Torrance) z cieniami + światło otoczenia + emisja.
// shadowMap / shadowCmp: tablica map cieni (deferred ma ją w set 1, forward - globalShadowMap z set 0).
// shadows: cienie słońca i lamp policzone wcześniej (shadowsForLighting) - w pętli po światłach nie ma już próbek map cieni.
float3 shadeSurface(SurfaceData s, Texture2DArray<float> shadowMap, SamplerComparisonState shadowCmp, PointShadows shadows)
{
    if (surfaceDebugViewActive())
    {
        if (debugView != kDebugLightingOnly) return surfaceDebugColor(s, shadowMap, shadowCmp);
        // Samo światło: ta sama scena, ale każda powierzchnia jasnoszara, matowa i bez emisji - widać, skąd
        // przychodzi światło i gdzie są cienie, bez tekstur.
        s.albedo = float3(0.7, 0.7, 0.7);
        s.metallic = 0.0;
        s.roughness = 0.8;
        s.emissive = float3(0.0, 0.0, 0.0);
        s.clearcoat = 0.0;
        s.sheenColor = float3(0.0, 0.0, 0.0);
        s.iridescence = 0.0;
        s.anisotropy = 0.0;
    }
    float3 N = s.normal;
    if (kRareLightingModes && lightingEnabled == 0u)
    {
        // Bez oświetlenia: sama tekstura; cień tylko przyciemnia, z siłą zależną od siły słońca (noc - bez cieni).
        float3 color = s.albedo;
        if ((shadowsEnabled != 0u || rtShadowsValid(s)) && directionalLightCount > 0u)
        {
            const float shadow = sunShadow(s, shadowMap, shadowCmp, N);
            const float strength = saturate(sceneLights[0].color.w * 0.5);
            color *= lerp(1.0, lerp(0.35, 1.0, shadow), strength);
        }
        return color;
    }

    float3 V = normalize(cameraPos.xyz - s.worldPos);
    float NdotV = max(dot(N, V), 0.0);
    const float roughness = max(s.roughness, 0.04);
    const bool hasSheen = dot(s.sheenColor, float3(1.0, 1.0, 1.0)) > 0.0;
    const float subsurface = saturate(s.subsurface);

    // Wszystko, co nie zależy od pojedynczych świateł, dodajemy do jednej sumy PRZED pętlą, a kolejność jest dobrana tak, żeby naraz
    // żyło jak najmniej liczb: od tego zależy, czy karta zmieści w rejestrach 16 pikseli (pomiar: doc/2_renderer/14_wydajnosc.md).
    // Bez obcinania do 1: scena jest w HDR (R16G16B16A16_SFLOAT), jasne miejsca (słońce w metalu, ogień)
    // zachowują jasność do mgły, mieszania przezroczystych i tonemapowania (post/tonemap.slang) - dopiero ono
    // zamienia ją na kolor ekranu. max(0) na końcu - bez ujemnych wartości z przybliżeń BRDF.
    float3 sum = s.emissive;

    // Lakier (clearcoat): gładka, bezbarwna warstwa nad powierzchnią (F0 = 4% jak szkło/lakier). Odbija część światła
    // własnym, ostrym odblaskiem; to, co odbił, nie dociera do farby pod spodem (mnożnik 1 - coatFresnel).
    const float coat = saturate(s.clearcoat);
    const float coatRoughness = max(s.clearcoatRoughness, 0.03);
    const float3 coatF0 = float3(0.04, 0.04, 0.04);
    float underCoat = 1.0;   // tyle światła dociera pod lakier i z powrotem
    if (coat > 0.0)
    {
        underCoat = 1.0 - FresnelSchlick(NdotV, coatF0).x * coat;
        SurfaceData coatSurface = s;
        coatSurface.roughness = coatRoughness;
        coatSurface.metallic = 0.0;   // lakier to przezroczysta warstwa niemetaliczna (F0 = 0.04)
        coatSurface.anisotropy = 0.0; // lakier jest gładki we wszystkich kierunkach (rysy są pod nim)
        coatSurface.rtFlags &= ~kRtReflectionsValid;   // odbicie RT liczone dla chropowatości podłoża, nie lakieru
        sum += environmentSpecular(coatSurface, V, NdotV, coatF0) * coat;
    }

    // Światło otoczenia (niebo w harmonikach sferycznych albo dwie barwy góra/dół - ambientLight). Z oświetleniem RT -
    // światło zebrane promieniami: niebo tam, gdzie je widać, i odbite od okolicznych powierzchni (zastępuje też GTAO).
    float3 skyAmbient;
    if (rtLightingValid(s))
        skyAmbient = s.rtIrradiance;
    else
        skyAmbient = ambientLight(N);
    skyAmbient *= s.ao * underCoat;
    sum += s.albedo * skyAmbient;
    // Meszek w świetle otoczenia: rozjaśnione krawędzie (patrzymy wzdłuż włókien) - przybliżenie bez całki.
    if (hasSheen)
        sum += s.sheenColor * skyAmbient * (0.25 + 0.75 * pow(1.0 - NdotV, 2.0));

    float3 F0 = lerp(float3(0.04, 0.04, 0.04), s.albedo, s.metallic);
    // Opalizacja zmienia barwę odbicia: zamiast stałego F0 - kolor interferencji, jasny przynajmniej jak lakier
    // (inaczej przezroczysta bańka z F0 = 4% pokazałaby tęczę ledwo widoczną).
    if (s.iridescence > 0.0)
    {
        const float strength = max(max(F0.r, max(F0.g, F0.b)), 0.35);
        F0 = lerp(F0, thinFilmReflectance(NdotV, s.iridescenceThickness) * strength, saturate(s.iridescence));
    }
    // Barwa rozproszona: metal jej nie ma. Dalej w pętli to ona zastępuje albedo i metaliczność (3 liczby zamiast 4).
    const float3 diffuse = s.albedo * (1.0 - s.metallic);
    sum += environmentSpecular(s, V, NdotV, F0) * underCoat;

    // Światła działające w tym punkcie: kierunkowe + lista klastra (shared/lighting/light_clusters.slang). Z cieniami RT - lista
    // klastra, który wybrał przebieg promieni (bity maski odpowiadają jej kolejnym pozycjom).
    const bool rtShadows = rtShadowsValid(s);
    LightRange range;
    if (rtShadows)
        range = lightsInCluster(s.rtCluster);
    else
        range = lightsAt(s.worldPos);
    for (uint k = 0; k < range.total; k++)
    {
        const uint lightIndex = lightIndexIn(range, k);
        float3 L;
        float3 radiance;
        uint valid;
        unpackDirectLight(lightIndex, s.worldPos, L, radiance, valid);
        if (valid == 0u) continue;
        // Klaster to pudełko, a światło kula albo stożek: część lamp z listy nie dociera do tego punktu (okno zasięgu albo stożek dają
        // zero). Cień i BRDF pomnożyłyby się przez zero, więc ich nie liczymy.
        if (max(radiance.r, max(radiance.g, radiance.b)) <= 0.0) continue;
        // Światło padające od tyłu powierzchni (N·L <= 0) jej nie oświetla - nie marnuj próbek mapy cieni.
        // Wyjątek: rozpraszanie podpowierzchniowe - światło przechodzi przez materiał na stronę w cieniu.
        const float NdotL = dot(N, L);
        if (NdotL <= 0.0 && subsurface <= 0.0) continue;
        float3 Lo = float3(0.0, 0.0, 0.0);   // to światło: podłoże pod lakierem
        float shadow = 1.0;
        if (rtShadows)
            shadow = rtShadowValue(s, k);
        else if (shadowsEnabled != 0u)
            shadow = shadowOfLight(shadows, lightIndex);
        if (NdotL > 0.0)
        {
            if (s.anisotropy > 0.0)
                Lo += pbrDirectLightAnisotropic(N, s.anisotropyDirection, V, diffuse, 0.0, roughness, s.anisotropy,
                                                NdotV, F0, L, radiance) * shadow;
            else
                Lo += pbrDirectLight(N, V, diffuse, 0.0, roughness, NdotV, F0, L, radiance) * shadow;
            // Odblask lakieru: ten sam wzór z czarnym kolorem (zostaje samo odbicie) i chropowatością lakieru.
            if (coat > 0.0)
                sum += pbrDirectLight(N, V, float3(0.0, 0.0, 0.0), 0.0, coatRoughness, NdotV, coatF0, L, radiance) * shadow * coat;
            if (hasSheen)
            {
                const float NdotH = saturate(dot(N, normalize(V + L)));
                Lo += s.sheenColor * sheenDistribution(NdotH, s.sheenRoughness) * sheenVisibility(NdotL, NdotV)
                      * radiance * NdotL * shadow;
            }
        }
        if (subsurface > 0.0)
        {
            // "Wrap lighting": światło zawija się za linię cienia własnego - zamiast NdotL bierzemy (NdotL + w) / (1 + w);
            // dodajemy tylko nadwyżkę ponad zwykły Lambert, który policzył pbrDirectLight. Cień rzucony przez
            // samą bryłę (mapa cieni) łagodzimy, bo światło i tak przechodzi przez materiał.
            const float wrap = saturate((NdotL + subsurface) / (1.0 + subsurface));
            const float softShadow = lerp(shadow, 1.0, 0.5 * subsurface);
            // Prześwit: światło zza obiektu, które przeszło przez cienką część w stronę kamery (ucho pod słońce).
            const float3 throughDir = normalize(L + N * 0.4);
            const float backLight = pow(saturate(dot(V, -throughDir)), 4.0) * subsurface;
            Lo += diffuse * radiance / PI
                  * ((wrap - saturate(NdotL)) * softShadow + backLight * 0.8);
        }
        sum += Lo * underCoat;
    }
    const float3 lit = max(sum, 0.0);
    // Podgląd klastrów: barwa liczby świateł lokalnych w klastrze tego punktu na tle przyciemnionej sceny.
    if (kRareLightingModes && lightClusterDebug != 0u && lightClustersEnabled != 0u)
        return lerp(lit * 0.3, lightClusterHeat(range.total - range.directional), 0.6);
    return lit;
}

// To, co leży między kamerą a powierzchnią: mgła odległości i mgła wojny (nieodkryty teren).
float3 applyAtmosphere(float3 color, float3 worldPos)
{
    if (surfaceDebugViewActive()) return color;   // podgląd danych bez mgły
    if (fogEnabled != 0u)
    {
        float dist = distance(cameraPos.xyz, worldPos);
        float fogFactor = saturate((fogEnd - dist) / (fogEnd - fogStart));
        color = lerp(fogColor.rgb, color, fogFactor);
    }
    if (fowEnabled != 0u)
    {
        float vis = fogOfWarVisibility(textures[fowTextureIndex], globalSampler,
                                       fogOfWarUv(worldPos, fowOriginX, fowOriginZ, fowSize));
        color = applyFogOfWar(color, vis, fowExplored);
    }
    return color;
}

// Oświetlenie z cieniami z set 0 (shadery forward: szkło, roślinność, woda) - najpierw cienie, potem światła.
float3 shadeSurfaceGlobalShadows(SurfaceData s)
{
    const PointShadows shadows = shadowsForLighting(globalShadowMap, globalShadowSampler, s.worldPos, s.normal, s.subsurface > 0.0);
    return shadeSurface(s, globalShadowMap, globalShadowSampler, shadows);
}

// Shadery forward: oświetlenie + atmosfera w jednym wywołaniu.
float3 shadeSurfaceForward(SurfaceData s)
{
    return applyAtmosphere(shadeSurfaceGlobalShadows(s), s.worldPos);
}
