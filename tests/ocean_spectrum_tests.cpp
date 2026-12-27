// Testy widma fal oceanu (object/ocean_spectrum.h): stan morza z wiatru, rozkład kierunków, gotowe amplitudy.
#include "object/ocean_spectrum.h"

#include <array>
#include <cmath>
#include <complex>
#include <cstdio>
#include <vector>

using namespace engine3d;

namespace {

int failures = 0;

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy.
void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("BŁĄD: %s\n", what);
        ++failures;
    }
}

// Silniejszy wiatr i dłuższy rozbieg dają dłuższe i wyższe fale, a morze w pełni rozwinięte już nie rośnie.
void seaStates() {
    const SeaState breeze = seaStateFor({.speed = 5.0f, .fetchKm = 100.0f});
    const SeaState gale = seaStateFor({.speed = 20.0f, .fetchKm = 100.0f});
    const SeaState lake = seaStateFor({.speed = 20.0f, .fetchKm = 5.0f});
    check(gale.heightDeviation > breeze.heightDeviation * 2.0f && gale.peakLength > breeze.peakLength, "silniejszy wiatr - większe fale");
    check(lake.heightDeviation < gale.heightDeviation && lake.peakLength < gale.peakLength, "krótki rozbieg - mniejsze fale");
    check(lake.heightDeviation / lake.peakLength > gale.heightDeviation / gale.peakLength, "krótki rozbieg - fale bardziej strome");
    const SeaState full = seaStateFor({.speed = 10.0f, .fetchKm = 1000.0f});
    const SeaState longer = seaStateFor({.speed = 10.0f, .fetchKm = 2000.0f});
    check(std::fabs(full.heightDeviation - longer.heightDeviation) < 1e-4f, "morze w pełni rozwinięte nie rośnie");
    // Znany wynik (Pierson-Moskowitz): wysokość znacząca 4 x odchylenie = ok. 0,21 U^2 / g.
    check(std::fabs(4.0f * full.heightDeviation - 0.21f * 100.0f / 9.81f) < 0.1f, "wysokość morza w pełni rozwiniętego");
}

// Energia po wszystkich kierunkach sumuje się do 1; fala szczytowa jest węższa niż krótkie.
void spreading() {
    const SeaState sea = seaStateFor({.speed = 12.0f, .fetchKm = 70.0f});
    for (float ratio : {0.5f, 0.9f, 1.0f, 1.5f, 3.0f, 10.0f}) {
        double sum = 0.0;
        constexpr int kSteps = 720;
        for (int i = 0; i < kSteps; ++i) {
            const float angle = (float(i) / kSteps * 2.0f - 1.0f) * 3.14159265f;
            sum += directionalSpread(sea.peakFrequency * ratio, angle, sea, 12.0f) * 2.0 * 3.14159265 / kSteps;
        }
        check(std::fabs(sum - 1.0) < 0.03, "rozkład kierunków sumuje się do 1");
    }
    auto sideways = [&](float ratio) {
        return directionalSpread(sea.peakFrequency * ratio, 1.5708f, sea, 12.0f) /
               directionalSpread(sea.peakFrequency * ratio, 0.0f, sea, 12.0f);
    };
    check(sideways(1.0f) < 0.05f && sideways(5.0f) > 0.3f, "długie fale wąsko z wiatrem, krótkie szeroko");
}

// Energia h0 kaskady 0 w kierunku świata (stopnie): suma |h0|^2 fal, które biegną w tę stronę (iloczyn skalarny > 0).
double energyTowards(const OceanSpectrum& s, float degrees) {
    const float angle = (degrees - kCascadeRotationDegrees[0]) * 3.14159265f / 180.0f;   // w układzie obróconej łaty
    const float dx = std::cos(angle), dz = std::sin(angle);
    constexpr int n = int(OceanSpectrum::kResolution);
    double sum = 0.0;
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const float mx = float(i < n / 2 ? i : i - n), mz = float(j < n / 2 ? j : j - n);
            if (mx * dx + mz * dz <= 0.0f) continue;
            const float* h = &s.amplitudes[size_t(j * n + i) * 4];
            sum += double(h[0]) * h[0] + double(h[1]) * h[1];
        }
    }
    return sum;
}

// Gotowe widmo: wysokość fal ze stanu morza, kierunek zgodny z wiatrem, płynna reakcja na małą zmianę wiatru.
void amplitudes() {
    OceanConfig config;
    const OceanWind wind{.speed = 15.0f, .directionDegrees = 90.0f, .fetchKm = 100.0f};
    const SeaState sea = seaStateFor(wind);
    const auto lengths = cascadeLengthsFor(sea.peakLength);
    const OceanSpectrum s = buildOceanSpectrum(config, wind, lengths);
    check(std::fabs(s.heightDeviation / sea.heightDeviation - 1.0f) < 0.1f, "wysokość tafli zgodna ze stanem morza");
    check(energyTowards(s, 90.0f) > 10.0 * energyTowards(s, 270.0f), "fale biegną z wiatrem (90 stopni = +Z)");

    OceanWind stronger = wind;
    stronger.speed += 0.1f;
    const OceanSpectrum next = buildOceanSpectrum(config, stronger, lengths);
    double difference = 0.0, total = 0.0;
    for (size_t i = 0; i < s.amplitudes.size(); ++i) {
        difference += std::pow(double(next.amplitudes[i]) - s.amplitudes[i], 2.0);
        total += std::pow(double(s.amplitudes[i]), 2.0);
    }
    check(std::sqrt(difference / total) < 0.05, "mała zmiana wiatru - prawie te same fale");

    config.waveHeightScale = 2.0f;
    check(buildOceanSpectrum(config, wind, lengths).heightDeviation > 1.8f * s.heightDeviation, "waveHeightScale podnosi fale");

    const OceanWind calm{.speed = 0.0f};
    const OceanSpectrum still = buildOceanSpectrum(OceanConfig{}, calm, cascadeLengthsFor(seaStateFor(calm).peakLength));
    check(std::isfinite(still.heightDeviation) && still.heightDeviation == 0.0f && still.cascadeSlope[2] == 0.0f, "cisza - gładka tafla");
    check(cascadesFit(lengths, sea.peakLength) && !cascadesFit(lengths, sea.peakLength * 8.0f), "dobór łat");
}

// Odwrotna FFT z ocean_fft.slang przepisana na CPU krok po kroku (inverseFftShared + butterfly4): 256 próbek w czterech krokach
// radix-4 po odwróceniu kolejności bitów. Zmiana algorytmu w shaderze = zmiana tutaj; test sprawdza wzory, nie sam shader.
std::vector<std::complex<double>> shaderInverseFft(const std::vector<std::complex<double>>& input) {
    constexpr unsigned kLog2Size = 8, kSize = 1u << kLog2Size;
    using Complex = std::complex<double>;
    std::vector<Complex> line(kSize);
    for (unsigned i = 0; i < kSize; ++i) {
        unsigned reversed = 0;
        for (unsigned bit = 0; bit < kLog2Size; ++bit) reversed |= ((i >> bit) & 1u) << (kLog2Size - 1u - bit);
        line[reversed] = input[i];
    }
    for (unsigned stage = 0; stage < kLog2Size; stage += 2) {
        for (unsigned thread = 0; thread < kSize / 4; ++thread) {
            const unsigned quarter = 1u << stage;
            const unsigned pos = thread & (quarter - 1u);
            const unsigned i0 = ((thread >> stage) << (stage + 2u)) + pos;
            const std::array<unsigned, 4> at{i0, i0 + quarter, i0 + 2 * quarter, i0 + 3 * quarter};
            const Complex w = std::polar(1.0, 2.0 * 3.14159265358979 * pos / (4.0 * quarter));
            const Complex t1 = line[at[1]] * w * w, t3 = line[at[3]] * w * w;
            const Complex b0 = line[at[0]] + t1, b1 = line[at[0]] - t1;
            const Complex b2 = (line[at[2]] + t3) * w, b3 = Complex(0.0, 1.0) * ((line[at[2]] - t3) * w);
            line[at[0]] = b0 + b2;
            line[at[1]] = b1 + b3;
            line[at[2]] = b0 - b2;
            line[at[3]] = b1 - b3;
        }
    }
    return line;
}

// Wynik FFT shadera = zwykła suma fal h(k) e^(ikx) (wolna, ale oczywista).
void inverseFft() {
    constexpr int n = 256;
    std::vector<std::complex<double>> input(n);
    for (int i = 0; i < n; ++i) input[size_t(i)] = {std::sin(i * 12.9898), std::cos(i * 78.233)};
    const auto fast = shaderInverseFft(input);
    double worst = 0.0;
    for (int x = 0; x < n; ++x) {
        std::complex<double> sum;
        for (int k = 0; k < n; ++k) sum += input[size_t(k)] * std::polar(1.0, 2.0 * 3.14159265358979 * ((k * x) % n) / n);
        worst = std::max(worst, std::abs(sum - fast[size_t(x)]));
    }
    check(worst < 1e-8, "FFT radix-4 zgodna z sumą fal");
}

}  // namespace

// Testy widma fal oceanu - bez okna i GPU.
int main() {
    seaStates();
    spreading();
    amplitudes();
    inverseFft();
    std::printf("ocean_spectrum_tests: %s (błędów: %d)\n", failures == 0 ? "OK" : "BŁĘDY", failures);
    return failures == 0 ? 0 : 1;
}
