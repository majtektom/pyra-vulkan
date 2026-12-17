// =====================================================================================
// Obrazy cieni RT wspólne dla trzech przebiegów (set 1 = traceLayout_ w ray_tracer.cpp, ten sam dla wszystkich):
//   rt_shadows.slang       (mainShadows)      - maska świateł piksela i odległość przeszkody,
//   rt_shadow_window.slang (mainShadowWindow) - półcień okna 4 x 4, promień rozmycia, znaczniki kafelków,
//   rt_shadow_blur.slang   (mainShadowBlur)   - rozmycie półcienia, wynik dla deferred.
// Format maski i kanałów półcienia: shared/raytracing/rt_shadow_encoding.slang.
// =====================================================================================

import shared.raytracing.rt_shadow_encoding;

// Maska świateł piksela (rtPackShadowMask) - pisze mainShadows, czytają okno i rozmycie, potem deferred.
[[vk::binding(4, 1)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> shadowMask;
// Miękkie cienie: półcień do 4 świateł piksela (mainShadowWindow; rtEncodeSoft, 0 - pusty kanał).
[[vk::binding(5, 1)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> shadowWindow;
// Ten sam półcień po rozmyciu (mainShadowBlur, promień 1-3 px wg szerokości półcienia) - czyta go deferred.
[[vk::binding(6, 1)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> shadowBlur;
// Znacznik kafelka 8 x 8 (1/8 rozdzielczości): 1 - któryś piksel ma półcień. Rozmycie pomija kafelki bez półcienia
// w okolicy, nie wczytując ich masek (przepustowość pamięci to tu główny koszt).
[[vk::binding(7, 1)]] [[vk::image_format("r32f")]] RWTexture2D<float> shadowTiles;
// Przeszkoda piksela (mainShadows): x - odległość od piksela do trafienia promienia cienia, y - numer światła listy + 1
// (pierwsze zasłonięte światło; 0 - żadne). Z niej mainShadowWindow szacuje szerokość półcienia.
[[vk::binding(8, 1)]] [[vk::image_format("rg16f")]] RWTexture2D<float2> shadowOccluder;
// Promień rozmycia półcienia piksela w pikselach (mainShadowWindow -> mainShadowBlur).
[[vk::binding(9, 1)]] [[vk::image_format("r16f")]] RWTexture2D<float> shadowBlurRadius;

// Największy promień rozmycia półcienia w pikselach: okno liczy promień do tej wartości (blurRadiusFor), a rozmycie
// wczytuje kafelek z obwódką tej szerokości (kBlurTile).
static const uint kMaxShadowBlurRadius = 3u;

// Maska piksela q (84 bity) i jego klaster - odczyt zapisu mainShadows.
uint3 loadMask(int2 q, out uint cluster)
{
    return rtUnpackShadowMask(shadowMask[q], cluster);
}
