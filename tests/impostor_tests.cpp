// Testy części impostorów niezależnych od GPU (object/impostor.h): prostokąty, siatka, mipmapy z zachowaniem pokrycia.
#include "object/impostor.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace engine3d;

namespace {

int failures = 0;

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy (kod wyjścia programu).
void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("BŁĄD: %s\n", what);
        ++failures;
    }
}

// 6 widoków dookoła (pary przeciwnych stron) + widok z góry; każdy prostokąt obejmuje model.
void cardsTest() {
    const Vec3 mn{-2.0f, 0.0f, -1.0f}, mx{2.0f, 10.0f, 3.0f};
    const float radius = 2.5f;
    const auto cards = impostorCards(mn, mx, radius, {});
    check(cards.size() == 7, "7 prostokątów (6 z boku + z góry)");
    for (uint32_t k = 0; k < 6 && cards.size() == 7; ++k) {
        const ImpostorCard& c = cards[k];
        const ImpostorCard& back = cards[(k + 3) % 6];
        check(c.frame == k, "klatka = numer widoku");
        check(std::fabs(dot(c.toViewer, back.toViewer) + 1.0f) < 1e-4f, "widok k i k+3 to dwie strony płaszczyzny");
        check(length(c.right) >= radius && length(c.up) >= 5.0f, "prostokąt obejmuje model");
        check(std::fabs(dot(normalize(c.right), c.toViewer)) < 1e-5f && std::fabs(c.toViewer.y) < 1e-6f,
              "pionowy prostokąt prostopadły do kierunku patrzenia");
        // Każda strona leży odrobinę bliżej swojego patrzącego niż oś modelu.
        check(dot(c.center - Vec3{0.0f, 5.0f, 1.0f}, c.toViewer) > 0.0f, "strona przesunięta do swojego patrzącego");
    }
    if (cards.size() == 7) {
        check(cards[6].toViewer.y > 0.99f && std::fabs(cards[6].center.y - 6.0f) < 1e-4f, "widok z góry na 0,6 wysokości");
    }
    check(impostorCards(mn, mx, radius, {.topView = false}).size() == 6, "bez widoku z góry - 6 prostokątów");
}

// Siatka: kolejność wierzchołków jak w silniku (cross(b - a, c - a) w stronę patrzącego), UV w swojej klatce.
void meshTest() {
    const auto cards = impostorCards({-1.0f, 0.0f, -1.0f}, {1.0f, 4.0f, 1.0f}, 1.0f, {});
    const MeshData m = buildImpostorMesh(cards, 4, 2);
    check(m.vertices.size() == 28 && m.indices.size() == 42, "4 wierzchołki i 2 trójkąty na prostokąt");
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        auto p = [&](uint32_t i) { const auto& v = m.vertices[i].position; return Vec3{v[0], v[1], v[2]}; };
        const Vertex& v0 = m.vertices[m.indices[t]];
        const Vec3 n{v0.normal[0], v0.normal[1], v0.normal[2]};
        const Vec3 geo = cross(p(m.indices[t + 1]) - p(m.indices[t]), p(m.indices[t + 2]) - p(m.indices[t]));
        check(dot(geo, n) > 0.0f, "trójkąt zwrócony przodem do patrzącego (konwencja silnika)");
        const uint32_t frame = static_cast<uint32_t>(t / 6);
        for (int k = 0; k < 3; ++k) {
            const auto& uv = m.vertices[m.indices[t + k]].texCoord;
            const float u0 = static_cast<float>(frame % 4) / 4.0f, v0f = static_cast<float>(frame / 4) / 2.0f;
            check(uv[0] >= u0 - 1e-6f && uv[0] <= u0 + 0.25f + 1e-6f && uv[1] >= v0f - 1e-6f && uv[1] <= v0f + 0.5f + 1e-6f,
                  "UV w klatce prostokąta");
        }
    }
}

// Mipmapy: rzadkie "liście" (40% pikseli) - zwykłe uśrednianie dałoby alfę 0,4 i z daleka nic nie przechodziłoby
// progu 0,5. Z zachowaniem pokrycia każdy poziom ma ~40% pikseli powyżej progu, a kolor się nie ściemnia.
void mipsTest() {
    constexpr uint32_t fs = 16, w = fs * 4, h = fs * 2;
    std::vector<uint8_t> atlas(size_t{w} * h * 4, 0);
    uint32_t rng = 12345;
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            rng = rng * 1664525u + 1013904223u;
            uint8_t* px = &atlas[(size_t{y} * w + x) * 4];
            px[0] = 200;   // kolor wszędzie (jak po rozlaniu), alfa tylko na "liściach"
            px[1] = 100;
            px[2] = 50;
            px[3] = ((rng >> 8) % 100) < 40 ? 255 : 0;
        }
    const auto mips = impostorMips(atlas, w, h, fs, true, 0.5f);
    check(mips.size() == 5, "poziomy do klatki 1 piksela (16 -> 1: 5 poziomów)");
    const float c0 = impostorCoverage(mips[0], w, fs, 1, 1, 0.5f);
    for (size_t level = 1; level + 1 < mips.size(); ++level) {
        const uint32_t lw = w >> level, lfs = fs >> level;
        const float c = impostorCoverage(mips[level], lw, lfs, 1, 1, 0.5f);
        check(std::fabs(c - c0) < 0.2f, "pokrycie klatki na mniejszym poziomie jak na poziomie 0");
        bool colorKept = true;
        for (size_t i = 0; i < mips[level].size(); i += 4)
            colorKept = colorKept && std::abs(int(mips[level][i]) - 200) <= 2 && std::abs(int(mips[level][i + 2]) - 50) <= 2;
        check(colorKept, "kolor bez ściemnienia od tła");
    }
}

} // namespace

// Testy impostorów bez GPU: kierunki kart atlasu, siatka impostora i mipmapy z zachowaniem pokrycia alfa.
int main() {
    cardsTest();
    meshTest();
    mipsTest();
    std::printf("impostor_tests: błędów %d\n", failures);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
