static const float PI = 3.14159265359;

/**
 * @brief Funkcja rozkładu mikrofasetek Trowbridge-Reitz GGX (Normal Distribution Function - NDF).
 * 
 * Określa stopień wyrównania mikropłaszczyzn (mikrofasetek) powierzchni względem
 * wektora połówkowego (Halfway vector H). Wpływa bezpośrednio na kształt i rozmycie
 * odblasku światła (specular highlight): im gładsza powierzchnia (mniejsza chropowatość),
 * tym bardziej skoncentrowany i jaśniejszy odblask.
 */
float DistributionGGX(float NdotH, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a; // Kwadrat chropowatości (zapewnia bardziej naturalne przejścia dla materiałów półmatowych)
    float NdotH2 = NdotH * NdotH;
    float nom = a2;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    denom = PI * denom * denom;
    return nom / denom;
}

/**
 * @brief Geometria Smitha (Geometry Shadowing/Masking Function).
 * 
 * Określa stopień samomaskowania (self-shadowing) mikrofasetek.
 * Wylicza prawdopodobieństwo, że światło odbite od mikrofasetki zostanie zablokowane
 * przez inną sąsiadującą mikrofasetkę na drodze do oka obserwatora (V) lub od światła (L).
 */
float GeometrySmith(float NdotV, float NdotL, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) / 8.0; // Współczynnik k dopasowany do światła kierunkowego bezpośredniego (Direct Lighting)
    float ggx1 = NdotV / (NdotV * (1.0 - k) + k);
    float ggx2 = NdotL / (NdotL * (1.0 - k) + k);
    return ggx1 * ggx2;
}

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
    return F0 + (1.0 - F0) * pow(max(1.0 - cosTheta, 0.0), 5.0);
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
    float3 H = normalize(V + L); // Wektor połówkowy (Halfway vector)
    float NdotL = max(dot(N, L), 0.0);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    // Wyliczenie trzech czynników fizycznych PBR
    float D = DistributionGGX(NdotH, roughness);
    float G = GeometrySmith(NdotV, NdotL, roughness);
    float3 F = FresnelSchlick(HdotV, F0);

    // Specular Cook-Torrance BRDF: D * G * F / (4 * (N.V) * (N.L))
    // Dodajemy małe 0.0001 w mianowniku w celu uniknięcia dzielenia przez zero przy kątach prostopadłych
    float3 specular = (D * G * F) / (4.0 * NdotV * NdotL + 0.0001);

    // kS to współczynnik odbicia zwierciadlanego (równy Fresnelowi)
    float3 kS = F;
    
    // kD to współczynnik rozproszenia dyfuzyjnego (energia nieskopiowana na odbicia).
    // Metale (metallic = 1.0) nie posiadają składowej dyfuzyjnej (wchłaniają światło załamane).
    float3 kD = (float3(1.0, 1.0, 1.0) - kS) * (1.0 - metallic);

    // Suma energii: dyfuzyjna (Lambertian: Color/PI) + zwierciadlana (specular) modulowana przez jasność źródła i kąt padania
    return (kD * baseColor / PI + specular) * radiance * NdotL;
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
