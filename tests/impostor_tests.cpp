// Testy części impostorów niezależnych od GPU (object/impostor.h): prostokąty, siatka, mipmapy.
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

// 6 widoków z boku, 6 z ukosa i 1 z góry; każdy prostokąt obejmuje model widziany ze swojego kierunku.
void cardsTest() {
    const Vec3 mn{-2.0f, 0.0f, -1.0f}, mx{2.0f, 10.0f, 3.0f};
    const Vec3 axis{0.0f, 5.0f, 1.0f};
    const float radius = 2.5f;
    const auto cards = impostorCards(mn, mx, radius, {});
    check(cards.size() == 13, "13 prostokątów (6 z boku, 6 z ukosa, 1 z góry)");
    if (cards.size() != 13) return;
    for (uint32_t k = 0; k < 12; ++k) {
        const ImpostorCard& c = cards[k];
        const Vec3 right = normalize(c.right), up = normalize(c.up);
        check(c.frame == k, "klatka = numer widoku");
        check(std::fabs(c.toViewer.y - (k < 6 ? 0.0f : std::sqrt(0.5f))) < 1e-4f, "pierścień poziomy i 45 stopni nad nim");
        check(std::fabs(dot(right, c.toViewer)) < 1e-5f && std::fabs(dot(up, c.toViewer)) < 1e-5f, "prostokąt prostopadły do kierunku patrzenia");
        check(dot(cross(right, up), c.toViewer) > 0.999f, "prawo, góra i kierunek do patrzącego tworzą układ prawoskrętny");
        // Skrajne punkty walca modelu mieszczą się w prostokącie.
        for (int i = 0; i < 16; ++i) {
            const float a = static_cast<float>(i) * 3.14159265f / 8.0f;
            for (const float y : {-5.0f, 5.0f}) {
                const Vec3 p{radius * std::cos(a), y, radius * std::sin(a)};
                check(std::fabs(dot(p, right)) <= length(c.right) && std::fabs(dot(p, up)) <= length(c.up), "prostokąt obejmuje model");
            }
        }
        check(length(c.center - axis) < 1e-4f, "prostokąt przechodzi przez środek modelu");
    }
    check(cards[12].toViewer.y > 0.99f && std::fabs(cards[12].center.y - 6.0f) < 1e-4f, "widok z góry na 0,6 wysokości");
}

// Siatka: kolejność wierzchołków jak w silniku (cross(b - a, c - a) w stronę patrzącego), UV w swojej klatce.
void meshTest() {
    const auto cards = impostorCards({-1.0f, 0.0f, -1.0f}, {1.0f, 4.0f, 1.0f}, 1.0f, {});
    const MeshData m = buildImpostorMesh(cards, 4, 4);
    check(m.vertices.size() == 52 && m.indices.size() == 78, "4 wierzchołki i 2 trójkąty na prostokąt");
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        auto p = [&](uint32_t i) { const auto& v = m.vertices[i].position; return Vec3{v[0], v[1], v[2]}; };
        const Vertex& v0 = m.vertices[m.indices[t]];
        const Vec3 n{v0.normal[0], v0.normal[1], v0.normal[2]};
        const Vec3 geo = cross(p(m.indices[t + 1]) - p(m.indices[t]), p(m.indices[t + 2]) - p(m.indices[t]));
        check(dot(geo, n) > 0.0f, "trójkąt zwrócony przodem do patrzącego (konwencja silnika)");
        const uint32_t frame = static_cast<uint32_t>(t / 6);
        for (int k = 0; k < 3; ++k) {
            const auto& uv = m.vertices[m.indices[t + k]].texCoord;
            const float u0 = static_cast<float>(frame % 4) / 4.0f, v0f = static_cast<float>(frame / 4) / 4.0f;
            check(uv[0] >= u0 - 1e-6f && uv[0] <= u0 + 0.25f + 1e-6f && uv[1] >= v0f - 1e-6f && uv[1] <= v0f + 0.25f + 1e-6f,
                  "UV w klatce prostokąta");
        }
    }
}

// Mipmapy: rzadkie "liście" (30% pikseli) w dwóch kolorach. Każdy poziom ma nadal ok. 30% liści (uśredniona alfa 0,3 nie
// przeszłaby progu 0,5 - drzewo by znikło), a kolory są prawdziwe - bez mieszania liści ze sobą i z tłem.
void mipsTest() {
    constexpr uint32_t fs = 64, w = fs * 4, h = fs * 4;
    std::vector<uint8_t> atlas(size_t{w} * h * 4, 0), normals(atlas.size(), 0);
    uint32_t rng = 12345;
    for (size_t i = 0; i < atlas.size(); i += 4) {
        rng = rng * 1664525u + 1013904223u;
        if ((rng >> 8) % 100 >= 30) continue;
        atlas[i] = normals[i] = (rng >> 20) % 2 ? 200 : 80;   // ten sam ślad w obu atlasach
        atlas[i + 3] = 255;
    }
    const auto mips = impostorMips(atlas, w, h, fs), normalMips = impostorMips(normals, w, h, fs);
    check(mips.size() == 7, "poziomy do klatki 1 piksela (64 -> 1: 7 poziomów)");
    for (size_t level = 0; level < mips.size(); ++level) {
        check(mips[level].size() == size_t{w >> level} * (h >> level) * 4, "rozmiar poziomu");
        size_t leaves = 0;
        bool real = true, sameChoice = true;
        for (size_t i = 0; i < mips[level].size(); i += 4) {
            const int color = mips[level][i], alpha = mips[level][i + 3];
            leaves += alpha == 255;
            real = real && ((alpha == 0 && color == 0) || (alpha == 255 && (color == 200 || color == 80)));
            sameChoice = sameChoice && normalMips[level][i] == color;
        }
        check(real, "piksel to prawdziwy liść albo tło, nie mieszanka");
        check(sameChoice, "atlas normalnych wybiera te same piksele co atlas koloru");
        const float cover = static_cast<float>(leaves) * 4.0f / static_cast<float>(mips[level].size());
        if (level <= 3) check(std::fabs(cover - 0.3f) < 0.06f, "gęstość liści jak na poziomie 0");
    }
}

} // namespace

// Testy impostorów bez GPU: kierunki kart atlasu, siatka impostora i mipmapy.
int main() {
    cardsTest();
    meshTest();
    mipsTest();
    std::printf("impostor_tests: błędów %d\n", failures);
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
