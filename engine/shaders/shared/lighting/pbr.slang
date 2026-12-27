static const float PI = 3.14159265359;

/**
 * @brief Przybliżenie Fresnela-Schlicka (Fresnel Reflexion Approximation).
 * 
 * Określa stosunek światła odbitego (Specular) do załamanego/wchłoniętego (Diffuse)
 * w zależności od kąta patrzenia. Im bardziej płaski kąt patrzania (kąt rozwarcia bliski 90 stopni),
 * tym silniejsze odbicie lustrzane na krawędziach obiektu (efekt Fresnela).
 * 
 * @param cosTheta Kosinus kąta pomiędzy wektorem patrzenia a wektorem połówkowym.
 * @param F0 Współczynnik odbicia pod kątem prostopadłym (specular reflectance at normal incidence).
 */
float3 FresnelSchlick(float cosTheta, float3 F0)
{
    // Piąta potęga mnożeniami - pow to w karcie logarytm i potęgowanie.
    const float x = max(1.0 - cosTheta, 0.0);
    const float x2 = x * x;
    return F0 + (1.0 - F0) * (x2 * x2 * x);
}

/**
 * @brief Wylicza oświetlenie PBR (Cook-Torrance BRDF) dla bezpośredniego światła punktowego/kierunkowego.
 * 
 * Łączy składową rozproszoną (Lambertian Diffuse) oraz zwierciadlaną (Cook-Torrance Specular BRDF):
 * f = kD * f_diffuse + kS * f_specular
 */
float3 pbrDirectLight(float3 N, float3 V, float3 baseColor, float metallic, float roughness,
                      float NdotV, float3 F0, float3 L, float3 radiance)
{
    const float NdotL = max(dot(N, L), 0.0);
    // Wektor połówkowy H = (V + L) / |V + L| występuje tylko w iloczynach, więc nie trzeba go budować: V i L są jednostkowe, stąd
    // |V + L|^2 = 2 + 2 V.L, H.V = (1 + V.L) / |V + L|, N.H = (N.V + N.L) / |V + L|.
    const float VdotL = dot(V, L);
    const float invLength = rsqrt(max(2.0 + 2.0 * VdotL, 1e-8));
    const float HdotV = saturate((1.0 + VdotL) * invLength);
    const float NdotH = saturate((dot(N, V) + dot(N, L)) * invLength);

    // D - rozkład mikrofasetek GGX (Trowbridge-Reitz): ile mikrościanek jest ustawionych jak lustro między V a L. Im gładsza powierzchnia,
    // tym węższy i jaśniejszy odblask: D = a2 / (pi * d^2).
    const float a = roughness * roughness;
    const float a2 = a * a;   // kwadrat chropowatości - bardziej naturalne przejścia dla materiałów półmatowych
    const float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    // G - zasłanianie się mikrościanek nawzajem (Smith, k dla światła bezpośredniego): iloczyn x / (x (1 - k) + k) dla V i L.
    const float r = roughness + 1.0;
    const float k = r * r * 0.125;
    const float smithV = NdotV * (1.0 - k) + k;
    const float smithL = NdotL * (1.0 - k) + k;
    // F - Fresnel: część światła odbita jak w lustrze, reszta wchodzi w materiał.
    const float3 F = FresnelSchlick(HdotV, F0);

    // Cook-Torrance: D * G * F / (4 N.V N.L); wszystkie mianowniki razem - jedno dzielenie zamiast czterech.
    // Małe 0.0001 chroni przed dzieleniem przez zero przy kątach prostopadłych.
    const float NdotVL = NdotV * NdotL;
    const float specular = a2 * NdotVL / (PI * d * d * smithV * smithL * (4.0 * NdotVL + 0.0001));

    // Energia, która się nie odbiła, rozprasza się w materiale (Lambert: barwa / pi). Metal nie rozprasza - pochłania ją.
    const float3 diffuse = (1.0 - F) * ((1.0 - metallic) / PI) * baseColor;
    return (diffuse + F * specular) * radiance * NdotL;
}

/**
 * @brief Odblask anizotropowy (metal szczotkowany) - GGX z dwiema chropowatościami: wzdłuż kierunku T (alphaT)
 * i w poprzek (alphaB). Rysy po szczotkowaniu biegną w poprzek T: mikrościanki są nachylone głównie w kierunku T,
 * więc odblask rozciąga się w pasek wzdłuż T. Wzory jak w glTF KHR_materials_anisotropy (rozkład GGX
 * anizotropowy i widoczność Smitha "height-correlated", Heitz 2014). Składowa rozproszona jak w pbrDirectLight.
 */
float3 pbrDirectLightAnisotropic(float3 N, float3 T, float3 V, float3 baseColor, float metallic, float roughness,
                                 float anisotropy, float NdotV, float3 F0, float3 L, float3 radiance)
{
    const float3 B = cross(N, T);
    const float3 H = normalize(V + L);
    const float NdotL = max(dot(N, L), 0.0);
    const float NdotH = max(dot(N, H), 0.0);
    const float HdotV = max(dot(H, V), 0.0);
    // glTF: wzdłuż T chropowatość rośnie od zwykłej do 1 z kwadratem siły, w poprzek zostaje zwykła.
    const float alpha = roughness * roughness;
    const float alphaT = max(lerp(alpha, 1.0, anisotropy * anisotropy), 1e-3);
    const float alphaB = max(alpha, 1e-3);
    // Rozkład mikrościanek: 1 / (pi aT aB ((T.H / aT)^2 + (B.H / aB)^2 + (N.H)^2)^2), zapis bez dzielenia przez małe liczby.
    const float a2 = alphaT * alphaB;
    const float3 f = float3(alphaB * dot(T, H), alphaT * dot(B, H), a2 * NdotH);
    const float w2 = a2 / max(dot(f, f), 1e-12);
    const float D = a2 * w2 * w2 / PI;
    // Widoczność (maskowanie mikrościanek) zawiera już mianownik 4 * N.L * N.V.
    const float lambdaV = NdotL * length(float3(alphaT * dot(T, V), alphaB * dot(B, V), NdotV));
    const float lambdaL = NdotV * length(float3(alphaT * dot(T, L), alphaB * dot(B, L), NdotL));
    const float Vis = 0.5 / max(lambdaV + lambdaL, 1e-5);
    const float3 F = FresnelSchlick(HdotV, F0);
    const float3 kD = (float3(1.0, 1.0, 1.0) - F) * (1.0 - metallic);
    return (kD * baseColor / PI + D * Vis * F) * radiance * NdotL;
}
