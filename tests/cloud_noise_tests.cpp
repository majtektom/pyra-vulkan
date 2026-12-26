// Tekstury szumu chmur (object/cloud_noise.h) - bez okna i GPU: rozkład wartości, powtarzalność i brak szwów na brzegach.
#include "object/cloud_noise.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace engine3d;

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "[ok]  " : "[BŁĄD]", what);
    if (!ok) ++failures;
}

// Liczba half (16 bitów) -> float; szum nie ma nieskończoności, więc wystarczą zwykłe i zdenormalizowane.
float halfToFloat(uint16_t h) {
    const float sign = (h & 0x8000u) ? -1.0f : 1.0f;
    const int exponent = (h >> 10) & 0x1F;
    const int mantissa = h & 0x3FF;
    return sign * (exponent == 0 ? std::ldexp(static_cast<float>(mantissa), -24)
                                 : std::ldexp(static_cast<float>(1024 + mantissa), exponent - 25));
}

// Siatka: wartości rozłożone równo w 0..255 (inaczej zachmurzenie z gry dawałoby inną ilość chmur) i zawsze te same.
void latticeTests() {
    const auto values = buildCloudLattice();
    check(values.size() == size_t{kCloudLatticeSize} * kCloudLatticeSize, "siatka: rozmiar");
    double sum = 0.0;
    size_t dark = 0;
    for (const uint8_t v : values) {
        sum += v;
        if (v < 64) ++dark;
    }
    const double count = static_cast<double>(values.size());
    check(std::abs(sum / count - 127.5) < 1.5, "siatka: średnia w połowie zakresu");
    check(std::abs(static_cast<double>(dark) / count - 0.25) < 0.01, "siatka: ćwierć wartości w dolnej ćwiartce");
    check(values == buildCloudLattice(), "siatka: za każdym razem taka sama");
}

// Komórki: gładki szum - sąsiednie teksele prawie równe, także przez brzeg kafla (tekstura się powtarza).
void cellTests() {
    const auto texels = buildCloudCells();
    const uint32_t n = kCloudCellSize;
    check(texels.size() == size_t{n} * n, "komórki: rozmiar");
    auto at = [&](uint32_t x, uint32_t y) { return halfToFloat(texels[size_t{y % n} * n + x % n]); };
    float inside = 0.0f, seam = 0.0f, lowest = 1e9f, highest = -1e9f;
    for (uint32_t y = 0; y < n; ++y) {
        for (uint32_t x = 0; x < n; ++x) {
            const float v = at(x, y);
            lowest = std::min(lowest, v);
            highest = std::max(highest, v);
            const float step = std::max(std::abs(at(x + 1, y) - v), std::abs(at(x, y + 1) - v));
            float& worst = x + 1 == n || y + 1 == n ? seam : inside;
            worst = std::max(worst, step);
        }
    }
    check(std::isfinite(lowest) && std::isfinite(highest) && lowest > -0.5f && highest < 1.5f, "komórki: zakres wartości");
    check(highest - lowest > 0.5f, "komórki: wyraźne kłęby");
    check(inside < 1.5f / static_cast<float>(kCloudTexelsPerCell), "komórki: bez skoków między tekselami");
    check(seam <= inside * 1.05f, "komórki: brzegi kafla pasują do siebie");
}

}  // namespace

int main() {
    latticeTests();
    cellTests();
    std::printf("koniec, błędów: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
