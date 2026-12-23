#include "object/ocean_spectrum.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace engine3d {

namespace {

constexpr float kPi = 3.141592654f;
constexpr float kTwoPi = 6.283185307f;
constexpr float kGravity = 9.81f;
constexpr uint32_t kN = OceanSpectrum::kResolution;
constexpr uint32_t kCascades = OceanSpectrum::kCascades;
// Bezwymiarowy rozbieg g F / U^2, od którego fale już nie rosną: biegną tak szybko jak wiatr i nie biorą od niego energii.
constexpr float kFullyDevelopedFetch = 1.7e4f;

// Liczba falowa próbki i (0..N-1) wzdłuż jednej osi łaty o boku length: najpierw częstotliwości dodatnie, potem ujemne
// (kolejność FFT - tak samo liczy waveVector w shaderze).
float waveNumber(uint32_t i, float length) {
    const int m = i < kN / 2 ? int(i) : int(i) - int(kN);
    return float(m) * kTwoPi / length;
}

// Kształt widma JONSWAP w funkcji pulsacji (bez stałej - wysokość fal i tak ustala skalowanie): ogon w^-5, odcięcie fal
// dłuższych od szczytowej i "czubek" podniesiony gamma razy - to on daje wyraźną, regularną długą falę.
float jonswapShape(float frequency, float peakFrequency, float gamma) {
    const float ratio = peakFrequency / frequency;
    const float width = frequency <= peakFrequency ? 0.07f : 0.09f;
    const float offset = (frequency / peakFrequency - 1.0f) / width;
    const float peak = std::pow(gamma, std::exp(-0.5f * offset * offset));
    const float ratio2 = ratio * ratio;
    return std::exp(-1.25f * ratio2 * ratio2) * peak / std::pow(frequency, 5.0f);
}

// Średni kwadrat nachylenia morza przy wietrze U (Cox i Munk - pomiar z odblasków słońca na zdjęciach morza).
float measuredSlopeVariance(float windSpeed) {
    return 0.003f + 0.00512f * windSpeed;
}

// Ile fal w ogóle wzbudza wiatr U: 0 przy ciszy (gładka tafla), 1 od 2 m/s. Słabszy powiew nie pokonuje napięcia
// powierzchniowego i lepkości wody, a wzory JONSWAP tego nie znają - dla nich najmniejszy wiatr też robi fale.
float calmFactor(float windSpeed) {
    const float t = std::clamp(windSpeed / 2.0f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Udział fali k w doładowaniu drobnych fal: 0 dla fal najdłuższej kaskady, w średniej narasta do 1 (4 x krótsza fala),
// w najmniejszej 1. Długie fale średniej kaskady niosą dużo wysokości - podbite razem z krótkimi podnosiłyby całe morze.
float detailWeight(float k, float detailStart) {
    return std::clamp(0.5f * std::log2(k / detailStart), 0.0f, 1.0f);
}

// Mnożnik b, przy którym fale x (1 + (b - 1) x udział) mają łącznie podane średnie nachylenie: równanie kwadratowe
// plain + 2 x mixed + x^2 weighted = cel^2, gdzie x = b - 1. Bez doładowania (1), gdy nachylenie już jest większe.
double detailBoost(double plain, double mixed, double weighted, double targetSlope) {
    const double missing = targetSlope * targetSlope - plain;
    if (missing <= 0.0 || weighted <= 0.0) return 1.0;
    const double x = (-mixed + std::sqrt(mixed * mixed + weighted * missing)) / weighted;
    return std::min(1.0 + x, 10.0);
}

}  // namespace

// Przycina wiatr do zakresu, w którym wzory mają sens.
OceanWind clampedWind(const OceanWind& wind) {
    OceanWind w = wind;
    w.speed = std::clamp(w.speed, 0.0f, 60.0f);
    w.fetchKm = std::clamp(w.fetchKm, 0.1f, 2000.0f);
    return w;
}

// Stan morza z wiatru: wzory JONSWAP na pulsację szczytową i energię w funkcji prędkości wiatru i rozbiegu.
SeaState seaStateFor(const OceanWind& wind) {
    const OceanWind w = clampedWind(wind);
    const float speed = std::max(w.speed, 0.5f);   // dzielenie przez prędkość; słabszy wiatr i tak gasi calmFactor
    const float u2 = speed * speed;
    const float fetch = std::min(kGravity * w.fetchKm * 1000.0f / u2, kFullyDevelopedFetch);
    SeaState sea;
    sea.peakFrequency = 22.0f * kGravity / speed * std::pow(fetch, -1.0f / 3.0f);
    sea.peakLength = kTwoPi * kGravity / (sea.peakFrequency * sea.peakFrequency);   // głęboka woda: w^2 = g k
    sea.heightDeviation = std::sqrt(1.6e-7f * fetch) * u2 / kGravity * calmFactor(w.speed);
    return sea;
}

// Rozkład cos^2s(kąt / 2) z wykładnikiem s zależnym od długości fali (Hasselmann 1980): fala szczytowa biegnie wąsko
// z wiatrem, im krótsza (albo dłuższa) od niej, tym szerzej się rozchodzi - drobne zmarszczki idą prawie we wszystkie strony.
float directionalSpread(float frequency, float angle, const SeaState& sea, float windSpeed) {
    const float ratio = frequency / sea.peakFrequency;
    const float windOverWave = windSpeed * sea.peakFrequency / kGravity;   // wiatr względem prędkości fali szczytowej
    const float s = ratio <= 1.0f ? 6.97f * std::pow(ratio, 4.06f)
                                  : 9.77f * std::pow(ratio, -2.33f - 1.45f * std::max(windOverWave - 1.17f, 0.0f));
    // Czynnik, przy którym suma po kole = 1: 2^(2s-1) / pi * G(s+1)^2 / G(2s+1), przybliżony wielomianem (bez funkcji gamma).
    const float s2 = s * s;
    const float normalization = s < 5.0f
        ? -0.000564f * s2 * s2 + 0.00776f * s2 * s - 0.044f * s2 + 0.192f * s + 0.163f
        : -4.80e-8f * s2 * s2 + 1.07e-5f * s2 * s - 9.53e-4f * s2 + 5.90e-2f * s + 3.93e-1f;
    return normalization * std::pow(std::fabs(std::cos(0.5f * angle)), 2.0f * s);
}

// Duża łata (8 fal szczytowych - nie widać jej powtórzeń z daleka), średnia i mała. Przy ciszy fale mają centymetry,
// ale łata nie maleje razem z nimi - kilkumetrowe kafelki powtarzałyby się na oczach gracza.
std::array<float, kCascades> cascadeLengthsFor(float peakLength) {
    const float length = std::max(peakLength, 5.0f) * 8.0f;
    return {length, length / 12.0f, length / 48.0f};
}

// Łata musi pomieścić co najmniej ok. 2 fale szczytowe, a fala szczytowa nie może być dla niej zbyt drobna.
bool cascadesFit(const std::array<float, kCascades>& lengths, float peakLength) {
    const float waves = lengths[0] / std::max(peakLength, 5.0f);
    return waves > 1.8f && waves < 40.0f;
}

// Każda fala siatki FFT dostaje losową amplitudę (rozkład normalny) o średniej energii z widma JONSWAP i rozkładu
// kierunków. Na końcu całość jest skalowana do wysokości fal ze stanu morza.
OceanSpectrum buildOceanSpectrum(const OceanConfig& config, const OceanWind& requestedWind,
                                 const std::array<float, kCascades>& cascadeLength) {
    const OceanWind wind = clampedWind(requestedWind);
    const SeaState sea = seaStateFor(wind);
    const float gamma = std::clamp(config.peakEnhancement, 1.0f, 20.0f);

    OceanSpectrum result;
    result.cascadeLength = cascadeLength;
    // Granice pasm: kaskada bierze fale dłuższe niż pół boku następnej łaty - krótsze odda następna (dokładniej,
    // bo ma gęstsze próbki). Fala z wierzchołka pasma ma w swojej kaskadzie co najmniej 10 próbek.
    const std::array<float, kCascades + 1> bandStart = {
        0.0f, 2.0f * kTwoPi / cascadeLength[1], 2.0f * kTwoPi / cascadeLength[2], 1e30f};

    std::vector<float> h0(size_t(kCascades) * kN * kN * 2, 0.0f);   // (re, im) dla każdej próbki
    // Przed skalowaniem: średni kwadrat wysokości i - na kaskadę - nachylenia (zwykły, x udział i x udział^2).
    double totalVariance = 0.0;
    std::array<double, kCascades> slopePlain{}, slopeMixed{}, slopeWeighted{};
    for (uint32_t c = 0; c < kCascades; ++c) {
        std::mt19937 random(9137u + c * 7919u);
        std::normal_distribution<float> gauss(0.0f, 1.0f);
        const float dk = kTwoPi / cascadeLength[c];
        const float windAngle = (wind.directionDegrees - kCascadeRotationDegrees[c]) * kPi / 180.0f;   // w układzie łaty
        for (uint32_t j = 0; j < kN; ++j) {
            for (uint32_t i = 0; i < kN; ++i) {
                const float gr = gauss(random), gi = gauss(random);   // zawsze dwie liczby - losy nie zależą od pasm
                const float kx = waveNumber(i, cascadeLength[c]);
                const float kz = waveNumber(j, cascadeLength[c]);
                const float k = std::sqrt(kx * kx + kz * kz);
                // Bez fali stałej (k = 0) i najwyższej częstotliwości (nie ma pary -k, pochodne wyszłyby zespolone).
                if (k < 1e-6f || i == kN / 2 || j == kN / 2) continue;
                if (k < bandStart[c] || k >= bandStart[c + 1]) continue;
                // Widmo po pulsacji -> po wektorze falowym: energia na jednostkę dkx dkz = S(w) D(kąt) (dw/dk) / k.
                const float frequency = std::sqrt(kGravity * k);
                const float density = jonswapShape(frequency, sea.peakFrequency, gamma) *
                                      directionalSpread(frequency, std::atan2(kz, kx) - windAngle, sea, wind.speed) *
                                      kGravity / (2.0f * frequency * k);
                const float amplitude = std::sqrt(density * 0.5f) * dk;
                const size_t index = (size_t(c) * kN * kN + size_t(j) * kN + i) * 2;
                h0[index + 0] = gr * amplitude;
                h0[index + 1] = gi * amplitude;
                const double energy = double(gr * amplitude) * (gr * amplitude) + double(gi * amplitude) * (gi * amplitude);
                // Średni kwadrat wysokości = suma |h(k)|^2 po falach (fala k i jej para -k: razem 2 x),
                // nachylenia: to samo x k^2 (pochodna fali to i k h).
                totalVariance += 2.0 * energy;
                const double slope = 2.0 * double(k) * k * energy;
                const double weight = detailWeight(k, bandStart[1]);
                slopePlain[c] += slope;
                slopeMixed[c] += slope * weight;
                slopeWeighted[c] += slope * weight * weight;
            }
        }
    }

    const double targetDeviation = sea.heightDeviation * std::max(config.waveHeightScale, 0.0f);
    const double scale = totalVariance > 0.0 ? targetDeviation / std::sqrt(totalVariance) : 0.0;
    // Długa, łagodna fala ma w widmie bardzo płaskie krótkie fale - tafla wyglądała jak lustro. Prawdziwe morze ma zawsze
    // drobną falę od wiatru, więc średnia i mała kaskada dostają co najmniej nachylenie rosnące z wiatrem jak w pomiarach
    // (0,1 i 0,2 przy 10 m/s); przy ciszy (calmFactor) tafla zostaje gładka.
    const double slopeFloor = calmFactor(wind.speed) * std::sqrt(measuredSlopeVariance(wind.speed) / measuredSlopeVariance(10.0f));
    const std::array<double, kCascades> minCascadeSlope = {0.0, 0.1 * slopeFloor, 0.2 * slopeFloor};

    // Skalowanie i doładowanie fal oraz sumy dla gotowego morza.
    double finalVariance = 0.0, finalChop = 0.0;
    for (uint32_t c = 0; c < kCascades; ++c) {
        const double scale2 = scale * scale;
        const double boost = detailBoost(slopePlain[c] * scale2, slopeMixed[c] * scale2, slopeWeighted[c] * scale2,
                                         minCascadeSlope[c]);
        double variance = 0.0, slopeVariance = 0.0;
        for (uint32_t j = 0; j < kN; ++j) {
            for (uint32_t i = 0; i < kN; ++i) {
                float* h = &h0[(size_t(c) * kN * kN + size_t(j) * kN + i) * 2];
                if (h[0] == 0.0f && h[1] == 0.0f) continue;   // fala spoza pasma kaskady
                const float kx = waveNumber(i, cascadeLength[c]);
                const float kz = waveNumber(j, cascadeLength[c]);
                const float k = std::sqrt(kx * kx + kz * kz);
                const float factor = float(scale * (1.0 + (boost - 1.0) * detailWeight(k, bandStart[1])));
                h[0] *= factor;
                h[1] *= factor;
                const double energy = double(h[0]) * h[0] + double(h[1]) * h[1];
                variance += 2.0 * energy;
                slopeVariance += 2.0 * double(k) * k * energy;
                // Średni kwadrat ściśnięcia tafli wzdłuż jednej osi - do doboru ostrości grzbietów. Wariancje osi to
                // var(dDx/dx) = suma 2 sx^2 |h|^2 i var(dDz/dz) = suma 2 sz^2 |h|^2; ich średnia to suma (sx^2 + sz^2) |h|^2
                // (czynnik 2 skraca się z dzieleniem przez 2 osie).
                const double sx = double(kx) * kx / k, sz = double(kz) * kz / k;
                finalChop += (sx * sx + sz * sz) * energy;
            }
        }
        finalVariance += variance;
        result.cascadeDeviation[c] = float(std::sqrt(variance));
        result.cascadeSlope[c] = float(std::sqrt(slopeVariance));
    }
    result.heightDeviation = float(std::sqrt(finalVariance));
    // Ostrość grzbietów: przesunięcia poziome tak duże, żeby typowe (RMS) ściśnięcie wzdłuż jednej osi wynosiło ok. 30% -
    // grzbiety ostre, a zawijają się (piana) tylko najwyższe. Przy łagodnym morzu pełne przesunięcie (1). To strojenie
    // przybliżone: pełny wyznacznik J (iloczyn osi i skos dDx/dz) zależy od kierunków fal, więc rzeczywiste ściśnięcie
    // tafli może się od tych 30% trochę różnić.
    const double chopDeviation = std::sqrt(finalChop);
    result.choppiness = chopDeviation > 0.0 ? float(std::min(1.0, 0.3 / chopDeviation)) : 1.0f;

    // Do bufora: (h0(k), sprzężone h0(-k)) - shader nie musi szukać pary.
    result.amplitudes.resize(size_t(kCascades) * kN * kN * 4);
    for (uint32_t c = 0; c < kCascades; ++c) {
        for (uint32_t j = 0; j < kN; ++j) {
            for (uint32_t i = 0; i < kN; ++i) {
                const size_t index = size_t(c) * kN * kN + size_t(j) * kN + i;
                const size_t mirror = size_t(c) * kN * kN + size_t((kN - j) % kN) * kN + (kN - i) % kN;
                result.amplitudes[index * 4 + 0] = h0[index * 2 + 0];
                result.amplitudes[index * 4 + 1] = h0[index * 2 + 1];
                result.amplitudes[index * 4 + 2] = h0[mirror * 2 + 0];
                result.amplitudes[index * 4 + 3] = -h0[mirror * 2 + 1];
            }
        }
    }
    return result;
}

}  // namespace engine3d
