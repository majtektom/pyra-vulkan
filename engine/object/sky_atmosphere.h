#pragma once
/**
 * sky_atmosphere.h - model atmosfery planety na CPU: ten sam rachunek rozpraszania co w shaderach
 * (engine/shaders/shared/sky/atmosphere_scatter.slang), żeby oświetlenie sceny pasowało do narysowanego nieba.
 *
 *   SkyAtmosphere air;                                     // domyślnie powietrze jak na Modrej z 13_space
 *   Vec3 sun = skySunTransmittance(air, 0.0f, sunDir.y);  // barwa słońca przy ziemi (czerwieni się przy horyzoncie)
 *   Vec3 sky = skyRadiance(air, {0, 1, 0}, sunDir, 0.0f); // kolor nieba w zenicie (np. barwa światła otoczenia)
 *
 * Skydome rysuje niebo z tych samych parametrów (SkydomeRenderer::setAtmosphere).
 */
#include "core/math.h"

namespace engine3d {

struct SkyAtmosphere {
    float radius = 200000.0f;                     // promień planety [m] - mniejszy niż Ziemi, horyzont bardziej "zakrzywiony"
    float height = 43200.0f;                      // grubość atmosfery [m]
    float scaleHeight = 4000.0f;                  // co tyle metrów gęstość powietrza spada e razy
    Vec3 rayleigh{1.05e-5f, 2.45e-5f, 6.0e-5f};   // rozpraszanie Rayleigha [1/m] (niebieski 6x silniej niż czerwony)
    float mie = 4.0e-6f;                          // zamglenie (pył, kropelki) [1/m]
    float mieG = 0.78f;                           // kierunkowość Mie - poświata wokół słońca
    float sunIntensity = 22.0f;                   // natężenie słońca w rachunku rozpraszania
    float exposure = 0.8f;                        // ekspozycja: kolor = 1 - exp(-światło * ekspozycja)
    float metersPerUnit = 1.0f;                   // ile metrów ma jednostka świata gry (wysokość kamery nad poziomem 0)
};

// Przepuszczalność powietrza na drodze do słońca z wysokości altitude [m]; sinElevation - sinus wysokości słońca nad
// horyzontem. (1,1,1) - słońce w zenicie nad atmosferą, przy horyzoncie zostaje głównie czerwień.
Vec3 skySunTransmittance(const SkyAtmosphere& air, float altitude, float sinElevation);

// Kolor nieba w kierunku dir (po ekspozycji, 0..1) dla słońca w kierunku sunDir, z wysokości altitude [m].
Vec3 skyRadiance(const SkyAtmosphere& air, const Vec3& dir, const Vec3& sunDir, float altitude, int steps = 16);

} // namespace engine3d
