// Testy widma fal oceanu (object/ocean_spectrum.h): stan morza z wiatru, rozkład kierunków, gotowe amplitudy.
#include "object/ocean_spectrum.h"

#include <cmath>
#include <cstdio>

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

}  // namespace

// Testy widma fal oceanu - bez okna i GPU.
int main() {
    seaStates();
    spreading();
    amplitudes();
    std::printf("ocean_spectrum_tests: %s (błędów: %d)\n", failures == 0 ? "OK" : "BŁĘDY", failures);
    return failures == 0 ? 0 : 1;
}
