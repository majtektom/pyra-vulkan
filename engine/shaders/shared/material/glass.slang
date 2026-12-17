// =====================================================================================
// Szkło (Material::transmission > 0) w shaderach forward. Obiekt przezroczysty nie widzi sceny za sobą inaczej
// niż przez mieszanie kolorów - a mieszanie nie umie ani załamać obrazu, ani go rozmyć. Dlatego renderer kopiuje
// kolor sceny po oświetleniu (przed przezroczystymi, renderer_scene_copy.cpp), a szkło czyta tę kopię:
//   - załamanie: promień wchodzący w szkło skręca (prawo Snella, refract) - próbkujemy kopię w miejscu ekranu,
//     w które trafiłby promień po przejściu "grubości" szkła,
//   - szkło matowe: chropowata powierzchnia rozprasza promienie, więc obraz za nią jest rozmyty - uśredniamy
//     próbki z koła, którego promień rośnie z chropowatością,
//   - odbicie: według Fresnela (pod małym kątem szkło odbija prawie wszystko, na wprost ok. 4%).
// =====================================================================================

import shared.lighting.surface_lighting;
import shared.lighting.pbr;
import shared.frame.globals;
import shared.material.surface;
import shared.frame.bindless;
import shared.frame.shadow_map;

// Szum "interleaved gradient" (Jimenez 2014): inna wartość w każdym pikselu, bez tekstury. Obraca wzór próbek
// rozmycia od piksela do piksela - zamiast widocznych kopii obrazu powstaje drobne, równe ziarno.
float glassPixelNoise(float2 pixel)
{
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

// Położenie punktu świata na ekranie w UV kopii sceny (0..1). Rzutowanie tymi samymi macierzami co obiekt,
// więc kierunek osi Y zgadza się z obrazem.
float2 glassScreenUv(float3 worldPos)
{
    float4 clip = mul(proj, mul(view, float4(worldPos, 1.0)));
    return clip.xy / max(clip.w, 1e-4) * 0.5 + 0.5;
}

// Miejsce na ekranie, w które trafia promień po przejściu `thickness` metrów w szkle o danym IOR.
float2 glassRefractedUv(SurfaceData s, float3 V, float ior, float thickness)
{
    // refract(kierunek padania, normalna, n1/n2): promień z powietrza (1.0) do szkła (ior).
    const float3 refracted = refract(-V, s.normal, 1.0 / max(ior, 1.0));
    return glassScreenUv(s.worldPos + refracted * thickness);
}

// Scena widziana przez szkło: załamana i rozmyta kopia koloru sceny.
// thickness - jak daleko w głąb szkła idzie promień, zanim weźmiemy kolor (metry; większa = silniejsze załamanie).
// dispersion > 0 - rozszczepienie: czerwień załamuje się z IOR - d/2, błękit z IOR + d/2, więc każdy kanał
// koloru czytamy z trochę innego miejsca (tęczowe brzegi jak w pryzmacie). Bez rozszczepienia - jedno miejsce.
float3 glassTransmittedColor(SurfaceData s, float3 V, float ior, float thickness, float dispersion, float2 pixel)
{
    const float2 uvG = glassRefractedUv(s, V, ior, thickness);
    const float2 uvR = dispersion > 0.0 ? glassRefractedUv(s, V, ior - dispersion * 0.5, thickness) : uvG;
    const float2 uvB = dispersion > 0.0 ? glassRefractedUv(s, V, ior + dispersion * 0.5, thickness) : uvG;

    // Rozmycie: 16 próbek na spirali (złoty kąt - równe pokrycie koła), gęściej przy środku (sqrt).
    // Promień w ułamku wysokości ekranu; składowa X skalowana proporcją ekranu, żeby koło nie było elipsą.
    const float radius = s.roughness * s.roughness * 0.08;
    const int kTaps = radius < 0.0005 ? 1 : 16;
    const float aspect = screenTexelX / max(screenTexelY, 1e-6);
    const float rotation = glassPixelNoise(pixel) * 6.2831853;
    float3 sum = float3(0.0, 0.0, 0.0);
    for (int i = 0; i < kTaps; ++i)
    {
        const float r = kTaps == 1 ? 0.0 : sqrt((i + 0.5) / kTaps) * radius;
        const float angle = i * 2.3999632 + rotation;
        const float2 offset = float2(cos(angle) * aspect, sin(angle)) * r;
        if (dispersion > 0.0)
        {
            sum.r += textures[sceneColorTextureIndex].SampleLevel(globalSampler, saturate(uvR + offset), 0).r;
            sum.g += textures[sceneColorTextureIndex].SampleLevel(globalSampler, saturate(uvG + offset), 0).g;
            sum.b += textures[sceneColorTextureIndex].SampleLevel(globalSampler, saturate(uvB + offset), 0).b;
        }
        else
        {
            sum += textures[sceneColorTextureIndex].SampleLevel(globalSampler, saturate(uvG + offset), 0).rgb;
        }
    }
    return sum / kTaps;
}

// Pełny kolor piksela szkła (z mgłą). transmission 0..1 - ile światła przechodzi (1 - czyste szkło; mniej -
// szkło mleczne, coraz bardziej zwykła powierzchnia). Kolor materiału (s.albedo) barwi przepuszczone światło.
// Opalizacja (s.iridescence) barwi odbicie - bańka mydlana to szkło bez załamania z opalizującą powierzchnią.
float3 shadeGlass(SurfaceData s, float transmission, float ior, float thickness, float dispersion, float2 pixel)
{
    const float3 V = normalize(cameraPos.xyz - s.worldPos);
    const float NdotV = saturate(dot(s.normal, V));
    // Odbicie na granicy powietrze/szkło: F0 = ((n - 1) / (n + 1))^2 (szkło 1.5 -> 4%), rośnie przy krawędziach.
    const float f0 = pow((ior - 1.0) / (ior + 1.0), 2.0);
    const float fresnel = FresnelSchlick(NdotV, float3(f0, f0, f0)).x;

    // Odbite światło: te same funkcje oświetlenia z czarnym albedo - zostaje sam połysk (słońce, niebo) i emisja.
    SurfaceData mirror = s;
    mirror.albedo = float3(0.0, 0.0, 0.0);
    mirror.metallic = 0.0;
    const float3 reflected = shadeSurface(mirror, globalShadowMap, globalShadowSampler);

    // Tło z kopii sceny ma już mgłę (i mgłę wojny) na całej drodze do kamery - także na odcinku przed szybą - więc
    // mgły nie dokładamy mu drugi raz. Mgła działa jak A * kolor + B (applyAtmosphere), a przez szkło widać tło
    // osłabione o odbitą część (1 - F): wynik = tło * (1 - F) + A * odbicie + F * B. A * odbicie + B to
    // applyAtmosphere(odbicie), a B samo - applyAtmosphere(0), stąd odjęcie (1 - F) * B.
    const float3 behind = glassTransmittedColor(s, V, ior, thickness, dispersion, pixel) * s.albedo;
    const float3 fogOnly = applyAtmosphere(float3(0.0, 0.0, 0.0), s.worldPos);
    float3 color = behind * (1.0 - fresnel) + applyAtmosphere(reflected, s.worldPos) - fogOnly * (1.0 - fresnel);
    // Częściowa przepuszczalność: domieszka zwykłej (rozpraszającej) powierzchni - ona dostaje pełną mgłę.
    if (transmission < 1.0)
        color = lerp(applyAtmosphere(shadeSurface(s, globalShadowMap, globalShadowSampler), s.worldPos), color,
                     transmission);
    return color;
}
