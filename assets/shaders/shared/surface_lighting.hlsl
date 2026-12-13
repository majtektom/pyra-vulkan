#ifndef SHARED_SURFACE_LIGHTING_HLSL
#define SHARED_SURFACE_LIGHTING_HLSL

// =====================================================================================
// JEDNO miejsce oświetlenia sceny. Używają go:
//   - przebieg deferred - cała scena nieprzezroczysta (budynki, modele, teren),
//   - shadery forward - obiekty przezroczyste (materiał domyślny z alfą, roślinność) i woda.
// Nowy efekt (rodzaj światła, cienie, mgła, pogoda) dopisany tutaj działa od razu w całej scenie.
// =====================================================================================

#include "shared/globals.hlsl"
#include "shared/surface.hlsl"
#include "shared/light_eval.hlsl"
#include "shared/shadow_pcf.hlsl"
#include "shared/fog_of_war.hlsl"
#include "shared/sh9.hlsl"
#include "shared/light_clusters.hlsl"
#include "shared/rt_lighting.hlsl"     // cienie i światło otoczenia ze śledzenia promieni (deferred)

// Ile światła otoczenia odbija powierzchnia (całka BRDF po półkuli) dla danego F0, chropowatości i kąta patrzenia -
// druga połowa metody "split sum" (pierwsza to rozmyta mapa otoczenia). Dokładnie to tabela 2D liczona z góry;
// tu dopasowanie analityczne Karisa (Unreal, wersja mobilna) - bez dodatkowej tekstury, błąd rzędu kilku procent.
// Przy krawędziach (NdotV -> 0) rośnie do 1 (Fresnel), przy chropowatych powierzchniach słabnie.
float3 envBrdfApprox(float3 F0, float roughness, float NdotV)
{
    const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
    const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
    const float4 r = roughness * c0 + c1;
    const float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
    const float2 ab = float2(-1.04, 1.04) * a004 + r.zw;
    return F0 * ab.x + ab.y;
}

// Odbicie otoczenia (to, co lustro, chrom, lakier albo woda pokazują poza światłami).
//
// Z mapą otoczenia (iblEnabled, renderer_ibl.cpp): kierunek odbicia R czyta niebo przechwycone do sześcianu, z poziomu
// mip rozmytego dla chropowatości powierzchni (ibl/ibl_prefilter.hlsl), razy envBrdfApprox. Chrom odbija prawdziwe
// niebo z chmurami i zachodem, chropowaty metal - jego rozmytą plamę. Słońca tu nie dodajemy - jego odbicie liczy
// światło bezpośrednie (GGX w evaluateLight).
//
// Bez mapy (gra bez nieba-feature'u, np. kosmos 13_space, albo ENGINE_IBL=0): przybliżenie - niebo z barw otoczenia
// (góra - ambientColor, dół - ambientGroundColor) i słońce jako plama odbicia.
//
// Matowe materiały niemetaliczne (liście, trawa, kora - roughness >= 0.5) odbić prawie nie dostają: ich odbicie byłoby
// słabe, ale niebieskie od nieba i dawało niebieskawe łaty na roślinach, a gry stroiły światło otoczenia bez niego.
float3 environmentSpecular(SurfaceData s, float3 V, float NdotV, float3 F0)
{
    float3 R = reflect(-V, s.normal);
    // Metal szczotkowany: odbicie otoczenia też rozciąga się wzdłuż kierunku anizotropii. Przybliżenie z glTF
    // (Sample Viewer): "zgięta" normalna - normalna przechylona w stronę płaszczyzny rozpiętej przez kierunek
    // anizotropii i V, tym mocniej, im większa siła i gładsza powierzchnia; odbijamy względem niej.
    if (s.anisotropy > 0.0)
    {
        const float3 anisoB = cross(s.normal, s.anisotropyDirection);
        const float3 bent = normalize(cross(cross(anisoB, V), anisoB));
        const float a = pow(1.0 - s.anisotropy * (1.0 - s.roughness), 4.0);
        R = reflect(-V, normalize(lerp(bent, s.normal, a)));
    }
    const float smoothness = saturate(1.0 - s.roughness);
    // Metal (także chropowaty) odbija zawsze - nie ma koloru rozproszonego, bez odbić byłby czarny w cieniu.
    const float weight = lerp(1.0 - smoothstep(0.35, 0.7, s.roughness), 1.0, s.metallic);
    // Odbicia RT (rt_lighting.hlsl): prawdziwe otoczenie zamiast nieba - posadzka odbija ściany i bryły. Zasłonięcie
    // jest już w promieniu, więc bez mnożenia przez ao.
    const float rtWeight = rtReflectionWeight(s);
    const float3 rtEnv = rtWeight > 0.0 ? rtReflectionColor(s) : float3(0.0, 0.0, 0.0);
    if (iblEnabled != 0u)
    {
        const float3 env = environmentMap.SampleLevel(environmentSampler, R, s.roughness * iblMaxLod).rgb * iblIntensity;
        return lerp(env * s.ao, rtEnv, rtWeight) * envBrdfApprox(F0, s.roughness, NdotV) * weight;
    }
    float3 Fenv = FresnelSchlick(NdotV, F0);
    const float gloss = smoothness * smoothness * (1.0 - smoothstep(0.30, 0.62, s.roughness));
    // Niebo: góra - ambientColor, dół - ambientGroundColor.
    const float3 sky = lerp(ambientGroundColor.rgb, ambientColor.rgb, saturate(R.y * 0.5 + 0.5));
    float3 result = sky * Fenv * gloss * s.ao;
    // Słońce: plama wokół kierunku odbicia. Wykładnik rośnie z gładkością (ostry błysk na lakierze),
    // a jasność bierzemy z pierwszego światła kierunkowego (radiance = kolor * intensywność).
    // Światła kierunkowe leżą na początku tablicy sceneLights.
    for (uint i = 0; i < directionalLightCount; i++)
    {
        const LightData light = sceneLights[i];
        const float3 L = normalize(light.direction.xyz);
        const float3 radiance = light.color.rgb * light.color.w;
        const float cosR = saturate(dot(R, L));
        const float exponent = exp2(9.0 * smoothness);           // gładkie: 512, chropowate: 1
        const float lobe = pow(cosR, exponent) * gloss;
        result += radiance * Fenv * lobe * 1.5 * s.ao;
    }
    return lerp(result, rtEnv * envBrdfApprox(F0, s.roughness, NdotV) * weight, rtWeight);
}

// Opalizacja: kolor odbicia od cienkiej przezroczystej warstwy (bańka mydlana, olej na wodzie). Fala odbita od
// górnej i od dolnej granicy warstwy nakłada się: przesunięcie = droga optyczna 2 * n * d * cos(kąta w warstwie)
// (+ pół fali przy odbiciu od gęstszego ośrodka). Dla każdej długości fali (R 650, G 532, B 450 nm) inne - stąd
// tęczowe pasy, które przesuwają się z kątem patrzenia. Wynik 0..1 na kanał.
// Światło nieba zebrane przez matową powierzchnię o normalnej N, z 9 harmonik sferycznych (renderer_ibl.cpp liczy je
// z przechwyconego nieba co kilka klatek). Piksel i obrazu ambientShIndex = współczynnik i (już po splocie z cos).
float3 shEvaluate9(float3 N)
{
    float b[9];
    shBasis9(N, b);
    float3 result = float3(0.0, 0.0, 0.0);
    for (uint i = 0u; i < 9u; ++i)
        result += textures[ambientShIndex].Load(int3(i, 0, 0)).rgb * b[i];
    return max(result, 0.0);
}

// Światło otoczenia (bez albedo i AO) padające na powierzchnię o normalnej N.
// - Z harmonikami nieba: barwa i kierunek z prawdziwego nieba - strona zwrócona do zachodu jest pomarańczowa, do
//   wschodu niebieska, spód widzi ziemię. Jasność skalujemy tak, żeby powierzchnia patrząca w górę dostała tyle co
//   dawniej (ambientColor * ambientStrength) - gry dobrały tę wartość pod siebie, zmienia się tylko rozkład.
// - Bez nich (IBL wyłączone, brak nieba): ambient hemisferyczny - w górę ambientColor, w dół ambientGroundColor.
float3 ambientLight(float3 N)
{
    if (ambientShIndex != 0xFFFFFFFFu)
    {
        const float3 lumaWeights = float3(0.2126, 0.7152, 0.0722);
        const float skyUp = dot(shEvaluate9(float3(0.0, 1.0, 0.0)), lumaWeights);
        const float reference = dot(ambientColor.rgb, lumaWeights);
        return shEvaluate9(N) * (ambientStrength * reference / max(skyUp, 1e-5));
    }
    // Powierzchnia patrząca w górę widzi niebo (ambientColor), w dół - ziemię (ambientGroundColor), pionowa po
    // trochu z obu. Zbocze odwrócone od słońca dostaje więc światło nieba z odcieniem i nie wygląda jak płaska,
    // czarna plama (którą łatwo wziąć za rzucony cień).
    return ambientStrength * lerp(ambientGroundColor.rgb, ambientColor.rgb, N.y * 0.5 + 0.5);
}

float3 thinFilmReflectance(float NdotV, float thicknessNm)
{
    const float filmIor = 1.33;
    const float sinT2 = (1.0 - NdotV * NdotV) / (filmIor * filmIor);   // prawo Snella: kąt wewnątrz warstwy
    const float cosT = sqrt(max(1.0 - sinT2, 0.0));
    const float pathDifference = 2.0 * filmIor * thicknessNm * cosT;
    const float3 wavelengths = float3(650.0, 532.0, 450.0);
    return 0.5 + 0.5 * cos(6.2831853 * (pathDifference / wavelengths + 0.5));
}

// Meszek tkaniny (sheen): rozkład "Charlie" (Estevez, Kulla 2017) - włókna sterczące z tkaniny odbijają światło
// głównie przy krawędziach (N·H małe), odwrotnie niż połysk GGX. roughness 0..1 (glTF sheenRoughness).
float sheenDistribution(float NdotH, float roughness)
{
    const float alpha = max(roughness * roughness, 0.001);
    const float invAlpha = 1.0 / alpha;
    const float sin2 = max(1.0 - NdotH * NdotH, 0.0001);
    return (2.0 + invAlpha) * pow(sin2, invAlpha * 0.5) / (2.0 * PI);
}

// Widoczność meszku (Neubelt, Pettineo 2013) - prosta, bez zacieniania mikrowłókien.
float sheenVisibility(float NdotL, float NdotV)
{
    return 1.0 / max(4.0 * (NdotL + NdotV - NdotL * NdotV), 0.0001);
}

// Światło padające na powierzchnię: wszystkie źródła (PBR Cook-Torrance) z cieniami + światło otoczenia + emisja.
// =====================================================================================
// Podglądy danych (panel F6, Renderer::setDebugView, ENGINE_DEBUG_VIEW=<numer>) - numery kDebug* w globals.hlsl
// = RenderDebugView w engine/render/renderer.h. Zamiast oświetlonego obrazu powierzchnia pokazuje jedną swoją
// wielkość. Liczy je shadeSurface, więc działają tak samo dla G-Buffera (deferred) i obiektów forward (szkło, woda).
// =====================================================================================
// Czy bieżący podgląd zastępuje kolor powierzchni (wtedy bez mgły i atmosfery).
bool surfaceDebugViewActive()
{
    return debugView != 0u && debugView <= kDebugLastSurfaceView;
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
    if (debugView == kDebugOverdraw) return float3(0.0, 0.0, 0.0);   // licznik ma tylko G-Buffer (deferred.hlsl)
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

// Cień słońca (światło 0) w punkcie powierzchni: bit maski RT albo mapa cieni; 1 - bez słońca / bez cieni.
float sunShadow(SurfaceData s, Texture2DArray<float> shadowMap, SamplerComparisonState shadowCmp, float3 N)
{
    if (directionalLightCount == 0u) return 1.0;
    if (rtShadowsValid(s)) return rtShadowBit(s, 0u);   // słońce jest pierwsze na każdej liście świateł
    if (shadowsEnabled == 0u) return 1.0;
    return sampleShadowPcf(shadowMap, shadowCmp, sceneLights[0], s.worldPos, N);
}

// shadowMap / shadowCmp: tablica map cieni (deferred ma ją w set 1, forward - globalShadowMap z set 0).
float3 shadeSurface(SurfaceData s, Texture2DArray<float> shadowMap, SamplerComparisonState shadowCmp)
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
    if (lightingEnabled == 0u)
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
    float roughness = max(s.roughness, 0.04);
    float3 F0 = lerp(float3(0.04, 0.04, 0.04), s.albedo, s.metallic);
    // Opalizacja zmienia barwę odbicia: zamiast stałego F0 - kolor interferencji, jasny przynajmniej jak lakier
    // (inaczej przezroczysta bańka z F0 = 4% pokazałaby tęczę ledwo widoczną).
    if (s.iridescence > 0.0)
    {
        const float strength = max(max(F0.r, max(F0.g, F0.b)), 0.35);
        F0 = lerp(F0, thinFilmReflectance(NdotV, s.iridescenceThickness) * strength, saturate(s.iridescence));
    }
    const bool hasSheen = dot(s.sheenColor, float3(1.0, 1.0, 1.0)) > 0.0;
    const float subsurface = saturate(s.subsurface);

    // Lakier (clearcoat): gładka, bezbarwna warstwa nad powierzchnią (F0 = 4% jak szkło/lakier). Odbija część światła
    // własnym, ostrym odblaskiem; to, co odbił, nie dociera do farby pod spodem (mnożnik 1 - coatFresnel).
    const float coat = saturate(s.clearcoat);
    const float coatRoughness = max(s.clearcoatRoughness, 0.03);
    const float3 coatF0 = float3(0.04, 0.04, 0.04);
    const float coatFresnel = coat > 0.0 ? FresnelSchlick(NdotV, coatF0).x * coat : 0.0;

    float3 Lo = float3(0.0, 0.0, 0.0);
    float3 coatLo = float3(0.0, 0.0, 0.0);
    // Światła działające w tym punkcie: kierunkowe + lista klastra (shared/light_clusters.hlsl). Z cieniami RT - lista
    // klastra, który wybrał przebieg promieni (bity maski odpowiadają jej kolejnym pozycjom).
    const bool rtShadows = rtShadowsValid(s);
    LightRange range;
    if (rtShadows)
        range = lightsInCluster(s.rtCluster);
    else
        range = lightsAt(s.worldPos);
    for (uint k = 0; k < range.total; k++)
    {
        const LightData light = sceneLights[lightIndexIn(range, k)];
        float3 L;
        float3 radiance;
        uint valid;
        unpackDirectLight(light, s.worldPos, L, radiance, valid);
        if (valid == 0u) continue;
        // Światło padające od tyłu powierzchni (N·L <= 0) jej nie oświetla - nie marnuj próbek mapy cieni.
        // Wyjątek: rozpraszanie podpowierzchniowe - światło przechodzi przez materiał na stronę w cieniu.
        const float NdotL = dot(N, L);
        if (NdotL <= 0.0 && subsurface <= 0.0) continue;
        float shadow = 1.0;
        if (rtShadows)
            shadow = rtShadowBit(s, k);
        else if (shadowsEnabled != 0u)
            shadow = sampleShadowPcf(shadowMap, shadowCmp, light, s.worldPos, N);
        if (NdotL > 0.0)
        {
            if (s.anisotropy > 0.0)
                Lo += pbrDirectLightAnisotropic(N, s.anisotropyDirection, V, s.albedo, s.metallic, roughness, s.anisotropy,
                                                NdotV, F0, L, radiance) * shadow;
            else
                Lo += pbrDirectLight(N, V, s.albedo, s.metallic, roughness, NdotV, F0, L, radiance) * shadow;
            // Odblask lakieru: ten sam wzór z czarnym kolorem (zostaje samo odbicie) i chropowatością lakieru.
            if (coat > 0.0)
                coatLo += pbrDirectLight(N, V, float3(0.0, 0.0, 0.0), 0.0, coatRoughness, NdotV, coatF0, L, radiance) * shadow * coat;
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
            Lo += s.albedo * (1.0 - s.metallic) * radiance / PI
                  * ((wrap - saturate(NdotL)) * softShadow + backLight * 0.8);
        }
    }
    // Światło otoczenia (niebo w harmonikach sferycznych albo dwie barwy góra/dół - ambientLight). Z oświetleniem RT -
    // światło zebrane promieniami: niebo tam, gdzie je widać, i odbite od okolicznych powierzchni (zastępuje też GTAO).
    float3 skyAmbient;
    if (rtLightingValid(s))
        skyAmbient = s.rtIrradiance;
    else
        skyAmbient = ambientLight(N);
    float3 ambient = s.albedo * skyAmbient * s.ao;
    // Meszek w świetle otoczenia: rozjaśnione krawędzie (patrzymy wzdłuż włókien) - przybliżenie bez całki.
    if (hasSheen)
        ambient += s.sheenColor * skyAmbient * s.ao * (0.25 + 0.75 * pow(1.0 - NdotV, 2.0));
    const float3 envSpecular = environmentSpecular(s, V, NdotV, F0);
    // Bez obcinania do 1: scena jest w HDR (R16G16B16A16_SFLOAT), jasne miejsca (słońce w metalu, ogień)
    // zachowują jasność do mgły, mieszania przezroczystych i tonemapowania (post/tonemap.hlsl) - dopiero ono
    // zamienia ją na kolor ekranu. max(0) - bez ujemnych wartości z przybliżeń BRDF.
    float3 coatEnv = float3(0.0, 0.0, 0.0);
    if (coat > 0.0)
    {
        SurfaceData coatSurface = s;
        coatSurface.roughness = coatRoughness;
        coatSurface.metallic = 0.0;   // lakier to przezroczysta warstwa niemetaliczna (F0 = 0.04)
        coatSurface.anisotropy = 0.0; // lakier jest gładki we wszystkich kierunkach (rysy są pod nim)
        coatSurface.rtFlags &= ~kRtReflectionsValid;   // odbicie RT liczone dla chropowatości podłoża, nie lakieru
        coatEnv = environmentSpecular(coatSurface, V, NdotV, coatF0) * coat;
    }
    const float3 underCoat = (ambient + Lo + envSpecular) * (1.0 - coatFresnel);
    const float3 lit = max(underCoat + coatLo + coatEnv + s.emissive, 0.0);
    // Podgląd klastrów: barwa liczby świateł lokalnych w klastrze tego punktu na tle przyciemnionej sceny.
    if (lightClusterDebug != 0u && lightClustersEnabled != 0u)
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

// Shadery forward: oświetlenie + atmosfera w jednym wywołaniu.
float3 shadeSurfaceForward(SurfaceData s)
{
    return applyAtmosphere(shadeSurface(s, globalShadowMap, globalShadowSampler), s.worldPos);
}

#endif
