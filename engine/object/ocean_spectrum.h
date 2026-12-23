#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "core/types.h"

namespace engine3d {

// Widmo fal oceanu: ile energii ma fala o danej długości i kierunku przy danym wietrze. Czysta matematyka na CPU
// (bez Vulkana - testy tests/ocean_spectrum_tests.cpp); wynik bierze OceanWaves (FFT na GPU).
//
// Model JONSWAP (pomiary na Morzu Północnym): stan morza wynika z prędkości wiatru i rozbiegu, czyli drogi, na której
// wiatr wieje nad wodą. Silniejszy wiatr albo dłuższy rozbieg = fale dłuższe i wyższe. Mały rozbieg (jezioro, zatoka)
// daje fale krótkie i strome, duży (otwarty ocean) - długie i łagodne.

// Długość i wysokość fal, jakie wzbudza wiatr.
struct SeaState {
    float peakFrequency = 0.0f;     // pulsacja fali szczytowej (najwięcej energii) [rad/s]
    float peakLength = 0.0f;        // długość fali szczytowej [m]
    float heightDeviation = 0.0f;   // odchylenie standardowe wysokości tafli [m] (wysokość znacząca fal = 4 x tyle)
};

// Wiatr w zakresie, w którym wzory mają sens (prędkość 0-60 m/s, 0 = gładka tafla, rozbieg 0,1-2000 km).
OceanWind clampedWind(const OceanWind& wind);
// Stan morza dla wiatru (wzory JONSWAP; przy bardzo dużym rozbiegu fale przestają rosnąć - morze w pełni rozwinięte).
SeaState seaStateFor(const OceanWind& wind);
// Rozkład energii na kierunki (Hasselmann): gęstość [1/rad] dla fali o pulsacji frequency biegnącej pod kątem angle
// do wiatru. Suma po pełnym kole = 1.
float directionalSpread(float frequency, float angle, const SeaState& sea, float windSpeed);

// Gotowe amplitudy startowe fal wszystkich kaskad.
struct OceanSpectrum {
    static constexpr uint32_t kCascades = 3;
    static constexpr uint32_t kResolution = 256;

    std::array<float, kCascades> cascadeLength{};   // bok łaty [m]
    std::vector<float> amplitudes;                  // na próbkę 4 liczby: h0(k) i sprzężone h0(-k)
    float heightDeviation = 0.0f;                   // odchylenie wysokości tafli [m] (z waveHeightScale)
    float choppiness = 1.0f;                        // siła przesunięć poziomych (ostrość grzbietów)
    std::array<float, kCascades> cascadeDeviation{};   // udział kaskad: odchylenie wysokości [m] (log, testy)
    std::array<float, kCascades> cascadeSlope{};       // i średnie nachylenie
};

// Obrót łaty każdej kaskady względem osi świata [stopnie]. Łaty ułożone równo z osiami powtarzałyby się rzędami - w ścieżce
// blasku słońca (wschód i zachód leżą na osi X) widać było pionowe pasy; każda pod innym kątem nie tworzy wspólnych rzędów.
// Amplitudy są w układzie obróconej łaty. Te same kąty (cos, sin) ma kCascadeAxis w ocean_common.slang.
inline constexpr std::array<float, OceanSpectrum::kCascades> kCascadeRotationDegrees{17.0f, 47.0f, 77.0f};

// Boki łat dobrane do długości fali szczytowej.
std::array<float, OceanSpectrum::kCascades> cascadeLengthsFor(float peakLength);
// Czy łaty o tych bokach oddadzą jeszcze fale o tej długości szczytowej (zmiana wiatru w trakcie gry ich nie rusza).
bool cascadesFit(const std::array<float, OceanSpectrum::kCascades>& lengths, float peakLength);

// Liczy widmo dla wiatru (ok. kilkunastu ms - w trakcie gry wołać w tle). Losowe fazy są zawsze te same, więc mała
// zmiana wiatru daje mało zmienione fale, a nie zupełnie inne morze.
OceanSpectrum buildOceanSpectrum(const OceanConfig& config, const OceanWind& wind,
                                 const std::array<float, OceanSpectrum::kCascades>& cascadeLength);

}  // namespace engine3d
