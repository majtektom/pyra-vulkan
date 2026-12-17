#pragma once
/**
 * noise.h - generatory szumu dla terenu, nieba, roślinności i efektów. Tylko nagłówek (bez .cpp), żeby mogły z niego
 * korzystać też biblioteki bez silnika renderującego (np. symulacja 13_space).
 *
 *   ValueNoise n{seed};  n.fbm(x / 200.0f, z / 200.0f, 5)      - szum wartości 2D (mapy, rozmieszczanie lasów, migotanie)
 *   noise::gradient3(x, y, z, seed)                              - szum gradientowy 3D (Perlin), bez szwów na kuli
 *   noise::fbm3(x, y, z, freq, oktawy, seed)                     - suma oktaw: duże formy + drobne nierówności
 *   noise::ridged3(...)                                          - ostre granie (pasma górskie)
 *   noise::craters3(x, y, z, głębokość, seed)                    - kratery (misa + wał) w komórkach siatki 3D
 *   noise::worley3(x, y, z, seed)                                - szum komórkowy: odległość do najbliższego losowego punktu
 *                                                                  (kłęby chmur, kamienie, łuski)
 *
 *   n.fbmTiled(x, z, okres, oktawy)                              - szum 2D, który łączy się na brzegach (kafelkowalne tekstury)
 *   noise::random01(a, b, c, seed)                               - "losowa" liczba 0..1 przypisana do trójki liczb całkowitych
 *                                                                  (powtarzalne rozrzucenie: odłamki, gwiazdy, kamienie)
 *
 * Wszystkie generatory są deterministyczne: ten sam seed daje zawsze ten sam wynik, więc teren da się odtworzyć z ziarna.
 * Odpowiedniki dla shaderów (niebo, chmury, gwiazdy): engine/shaders/shared/math/noise.slang.
 */
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace engine3d {

/**
 * @brief Szum wartości 2D (value noise) z fbm - do proceduralnego terenu, rozmieszczania lasów itp.
 *
 * Wartości w zakresie mniej więcej -1..1, ciągłe (sąsiednie punkty mają podobne wartości).
 * Skala wejścia decyduje o "rozmiarze" struktur: x/200 = wzgórza co ~200 jednostek.
 */
struct ValueNoise {
    uint32_t seed = 1;

    // Pseudolosowa wartość -1..1 w węźle siatki (x, z).
    [[nodiscard]] float hash(int x, int z) const {
        uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u + seed * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        h ^= h >> 16;
        return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu) * 2.0f - 1.0f;
    }

    // Wartość w dowolnym punkcie: interpolacja (smoothstep) czterech sąsiednich węzłów.
    [[nodiscard]] float value(float x, float z) const {
        const int ix = static_cast<int>(std::floor(x));
        const int iz = static_cast<int>(std::floor(z));
        const float fx = x - static_cast<float>(ix);
        const float fz = z - static_cast<float>(iz);
        const float ux = fx * fx * (3.0f - 2.0f * fx);
        const float uz = fz * fz * (3.0f - 2.0f * fz);
        const float a = hash(ix, iz), b = hash(ix + 1, iz);
        const float c = hash(ix, iz + 1), d = hash(ix + 1, iz + 1);
        return (a + (b - a) * ux) * (1.0f - uz) + (c + (d - c) * ux) * uz;
    }

    // Fractal Brownian motion: suma oktaw (każda 2x drobniejsza i 2x słabsza), znormalizowana do -1..1.
    [[nodiscard]] float fbm(float x, float z, int octaves) const {
        float sum = 0.0f, amp = 0.5f, freq = 1.0f, norm = 0.0f;
        for (int i = 0; i < octaves; ++i) {
            sum += value(x * freq + static_cast<float>(i) * 17.3f, z * freq - static_cast<float>(i) * 9.1f) * amp;
            norm += amp;
            amp *= 0.5f;
            freq *= 2.03f;
        }
        return sum / norm;
    }

    // Szum wartości powtarzający się co `period` komórek: węzły siatki są brane modulo okres, więc prawa krawędź
    // pasuje do lewej. Do tekstur kafelkowanych (x, z w komórkach, 0..period).
    [[nodiscard]] float valueTiled(float x, float z, int period) const {
        const int ix = static_cast<int>(std::floor(x)), iz = static_cast<int>(std::floor(z));
        const float fx = x - static_cast<float>(ix), fz = z - static_cast<float>(iz);
        const float ux = fx * fx * (3.0f - 2.0f * fx), uz = fz * fz * (3.0f - 2.0f * fz);
        auto wrap = [period](int v) { return ((v % period) + period) % period; };
        const int x0 = wrap(ix), x1 = wrap(ix + 1), z0 = wrap(iz), z1 = wrap(iz + 1);
        const float a = hash(x0, z0), b = hash(x1, z0), c = hash(x0, z1), d = hash(x1, z1);
        return (a + (b - a) * ux) * (1.0f - uz) + (c + (d - c) * ux) * uz;
    }

    // Kafelkowalne fbm: u, v w zakresie 0..1 (cała tekstura), pierwsza oktawa ma `period` komórek, każda następna 2x
    // więcej (okresy dzielą się przez siebie - tekstura łączy się na brzegach na każdej oktawie). gain - siła kolejnej oktawy.
    [[nodiscard]] float fbmTiled(float u, float v, int period, int octaves, float gain = 0.5f) const {
        float sum = 0.0f, amp = 1.0f, norm = 0.0f;
        for (int i = 0; i < octaves; ++i) {
            const ValueNoise octave{seed + static_cast<uint32_t>(i) * 101u};
            sum += octave.valueTiled(u * static_cast<float>(period), v * static_cast<float>(period), period) * amp;
            norm += amp;
            amp *= gain;
            period *= 2;
        }
        return sum / norm;
    }
};

namespace noise {

// Pseudolosowa liczba 32-bitowa dla węzła siatki 3D (x, y, z) i ziarna.
[[nodiscard]] inline uint32_t hash3(int x, int y, int z, int seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u +
                 static_cast<uint32_t>(z) * 2147483647u + static_cast<uint32_t>(seed) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h = (h ^ (h >> 15)) * 2246822519u;
    return h ^ (h >> 16);
}

// "Losowa" liczba 0..1 przypisana do trójki liczb całkowitych (np. numer odłamka i numer cechy) - zawsze ta sama.
// Zamiast starego triku frac(sin(x) * 43758), który na różnych procesorach i dla dużych x daje kiepskie wyniki.
[[nodiscard]] inline double random01(int a, int b, int c, int seed) {
    return static_cast<double>(hash3(a, b, c, seed) & 0xFFFFFFu) / static_cast<double>(0xFFFFFFu);
}

namespace detail {
// Iloczyn skalarny z jednym z 12 kierunków (do środków krawędzi sześcianu) wybranym przez hash.
inline double gradDot(uint32_t h, double x, double y, double z) {
    switch (h % 12u) {
    case 0: return x + y;
    case 1: return -x + y;
    case 2: return x - y;
    case 3: return -x - y;
    case 4: return x + z;
    case 5: return -x + z;
    case 6: return x - z;
    case 7: return -x - z;
    case 8: return y + z;
    case 9: return -y + z;
    case 10: return y - z;
    default: return -y - z;
    }
}
} // namespace detail

/**
 * Szum gradientowy 3D (Perlin), mniej więcej -1..1. W węzłach siatki wartość wynosi 0, a nachylenie jest losowe - stąd
 * mniej "kwadratowy" wygląd niż w szumie wartości. Na kuli nie ma szwów: próbkujemy go w punkcie kierunek * częstotliwość.
 * Liczony w double: na planecie częstotliwości sięgają tysięcy, float traciłby dokładność.
 */
[[nodiscard]] inline double gradient3(double px, double py, double pz, int seed) {
    const double fx = std::floor(px), fy = std::floor(py), fz = std::floor(pz);
    const int ix = static_cast<int>(fx), iy = static_cast<int>(fy), iz = static_cast<int>(fz);
    const double x = px - fx, y = py - fy, z = pz - fz;
    auto fade = [](double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); };   // gładkie także w 2. pochodnej
    const double u = fade(x), v = fade(y), w = fade(z);
    auto g = [&](int dx, int dy, int dz) { return detail::gradDot(hash3(ix + dx, iy + dy, iz + dz, seed), x - dx, y - dy, z - dz); };
    auto mix = [](double a, double b, double t) { return a + (b - a) * t; };
    return mix(mix(mix(g(0, 0, 0), g(1, 0, 0), u), mix(g(0, 1, 0), g(1, 1, 0), u), v),
               mix(mix(g(0, 0, 1), g(1, 0, 1), u), mix(g(0, 1, 1), g(1, 1, 1), u), v), w);
}

/**
 * Fractal Brownian motion na szumie gradientowym 3D: oktawy coraz drobniejsze (x2,03) i słabsze (x gain), znormalizowane.
 * freq - częstotliwość pierwszej oktawy (punkt (x, y, z) jest przez nią mnożony), seed - każda oktawa dostaje inne ziarno.
 */
[[nodiscard]] inline double fbm3(double x, double y, double z, double freq, int octaves, int seed, double gain = 0.5) {
    double sum = 0.0, amp = 1.0, norm = 0.0;
    for (int i = 0; i < octaves; ++i) {
        sum += gradient3(x * freq, y * freq, z * freq, seed + i * 17) * amp;
        norm += amp;
        amp *= gain;
        freq *= 2.03;
    }
    return sum / norm;
}

/**
 * Szum grzbietowy 0..1: 1 - |szum| daje ostre granie, a każda oktawa jest tłumiona przez poprzednią (drobne grzbiety
 * tylko na wysokich graniach, doliny zostają gładkie). Do pasm górskich.
 */
[[nodiscard]] inline double ridged3(double x, double y, double z, double freq, int octaves, int seed) {
    double sum = 0.0, amp = 1.0, norm = 0.0, prev = 1.0;
    for (int i = 0; i < octaves; ++i) {
        double n = 1.0 - std::abs(gradient3(x * freq, y * freq, z * freq, seed + i * 31)) * 1.6;
        n = std::max(0.0, n);
        n *= n;
        sum += n * amp * prev;
        norm += amp;
        prev = std::min(1.0, n * 1.4);
        amp *= 0.5;
        freq *= 2.1;
    }
    return sum / norm;
}

/**
 * Kratery: przestrzeń dzielona na komórki o boku 1; w co czwartej komórce losowy krater (środek i wielkość z hash).
 * Wynik to zmiana wysokości: misa (do -0,9 głębokości) z wałem dookoła. Punkt (x, y, z) podajemy już w jednostkach
 * komórek, np. kierunek * (promień planety / wielkość komórki). Kilka wywołań z różnymi komórkami = kratery wielu rozmiarów.
 */
[[nodiscard]] inline double craters3(double x, double y, double z, double depth, int seed) {
    const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y)), cz = static_cast<int>(std::floor(z));
    double h = 0.0;
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dz = -1; dz <= 1; ++dz) {
                const uint32_t r = hash3(cx + dx, cy + dy, cz + dz, seed);
                if ((r & 3u) != 0u) continue;
                auto frac = [&](int shift) { return static_cast<double>((r >> shift) & 0xFFu) / 255.0; };
                const double ox = cx + dx + 0.2 + 0.6 * frac(8), oy = cy + dy + 0.2 + 0.6 * frac(16), oz = cz + dz + 0.2 + 0.6 * frac(24);
                const double size = 0.25 + 0.4 * frac(2);
                const double d = std::sqrt((x - ox) * (x - ox) + (y - oy) * (y - oy) + (z - oz) * (z - oz)) / size;
                if (d > 1.6) continue;
                const double bowl = d < 1.0 ? (d * d - 1.0) : 0.0;                    // misa
                const double rim = std::exp(-(d - 1.0) * (d - 1.0) * 18.0) * 0.32;    // wał
                h += (bowl * 0.9 + rim) * depth * size;
            }
        }
    }
    return h;
}

/**
 * Szum komórkowy (Worley) 0..~1: przestrzeń dzielona na komórki o boku 1, w każdej losowy punkt; wynik to odległość do
 * najbliższego z nich. 1 - worley daje kopułki ("kłęby" chmur), sam worley - sieć szczelin (spękana ziemia, łuski).
 */
[[nodiscard]] inline double worley3(double x, double y, double z, int seed) {
    const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y)), cz = static_cast<int>(std::floor(z));
    double best = 1e9;
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dz = -1; dz <= 1; ++dz) {
                const uint32_t r = hash3(cx + dx, cy + dy, cz + dz, seed);
                const double px = cx + dx + static_cast<double>(r & 0x3FFu) / 1023.0;
                const double py = cy + dy + static_cast<double>((r >> 10) & 0x3FFu) / 1023.0;
                const double pz = cz + dz + static_cast<double>((r >> 20) & 0x3FFu) / 1023.0;
                best = std::min(best, (x - px) * (x - px) + (y - py) * (y - py) + (z - pz) * (z - pz));
            }
        }
    }
    return std::sqrt(best);
}

} // namespace noise
} // namespace engine3d
