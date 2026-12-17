// =====================================================================================
// Światło otoczenia powierzchni - to, co przychodzi z całego nieba, a nie z pojedynczych świateł:
//   - environmentSpecular: odbicie otoczenia (mapa nieba IBL albo odbicia RT, bez nieba - przybliżenie barwami),
//   - ambientLight: światło rozproszone nieba zebrane przez matową powierzchnię (9 harmonik sferycznych albo dwie
//     barwy góra/dół).
// Używa go shadeSurface (surface_lighting.slang) oraz przebiegi RT, które cieniują trafione powierzchnie
// (rt_reflect.slang, rt_gi_denoise.slang) - te importują tylko ten moduł, bez całego oświetlenia.
// =====================================================================================

import shared.frame.globals;
import shared.material.surface;
import shared.math.sh9;
import shared.raytracing.rt_lighting;     // odbicia RT (rtReflectionWeight / rtReflectionColor)
import shared.lighting.pbr;
import shared.lighting.light_types;
import shared.frame.bindless;
import shared.frame.environment_map;
import shared.frame.scene_lights;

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
// mip rozmytego dla chropowatości powierzchni (ibl/ibl_prefilter.slang), razy envBrdfApprox. Chrom odbija prawdziwe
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
    // Odbicia RT (rt_lighting.slang): prawdziwe otoczenie zamiast nieba - posadzka odbija ściany i bryły. Zasłonięcie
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
        const float3 L = light.direction.xyz;   // jednostkowy - normalizuje go setLights na CPU
        const float3 radiance = light.color.rgb * light.color.w;
        const float cosR = saturate(dot(R, L));
        const float exponent = exp2(9.0 * smoothness);           // gładkie: 512, chropowate: 1
        const float lobe = pow(cosR, exponent) * gloss;
        result += radiance * Fenv * lobe * 1.5 * s.ao;
    }
    return lerp(result, rtEnv * envBrdfApprox(F0, s.roughness, NdotV) * weight, rtWeight);
}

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
        // Współczynniki są już podzielone przez jasność nieba nad głową (mainSh) - zostaje skala gry.
        const float reference = dot(ambientColor.rgb, float3(0.2126, 0.7152, 0.0722));
        return shEvaluate9(N) * (ambientStrength * reference);
    }
    // Powierzchnia patrząca w górę widzi niebo (ambientColor), w dół - ziemię (ambientGroundColor), pionowa po
    // trochu z obu. Zbocze odwrócone od słońca dostaje więc światło nieba z odcieniem i nie wygląda jak płaska,
    // czarna plama (którą łatwo wziąć za rzucony cień).
    return ambientStrength * lerp(ambientGroundColor.rgb, ambientColor.rgb, N.y * 0.5 + 0.5);
}
