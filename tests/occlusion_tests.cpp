// Testy testu zasłonięcia (render/hiz_occlusion.h): kafle głębokości "ściany" przed kamerą, pudełka za nią,
// przed nią, poza ekranem i paralaksa po ruchu kamery.
#include "render/hiz_occlusion.h"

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

// Kamera w (0,0,0) patrzy w -Z, ekran 320 x 160 (20 x 10 kafli). Ściana na odległości `wall` zasłania cały
// ekran poza kolumnami kafli [skyFrom, ...) - tam widać niebo (głębokość 1).
struct Setup {
    Matrix4 proj = perspective(1.0f, 2.0f, 0.5f, 1000.0f);
    std::vector<float> tiles;
    HiZFrame frame;

    // Buduje sztuczne kafle głębokości: ściana na odległości wall w kolumnach < skyFrom, dalej niebo (głębokość 1).
    Setup(float wall, uint32_t skyFrom) {
        frame.width = 320;
        frame.height = 160;
        frame.tilesX = 20;
        frame.tilesY = 10;
        frame.viewProj = multiply(proj, lookAt(Vec3{0, 0, 0}, Vec3{0, 0, -1}, Vec3{0, 1, 0}));
        frame.projA = -proj.values[10];
        frame.projB = -proj.values[14];
        frame.focalPixels = proj.values[5] < 0 ? -proj.values[5] * 80.0f : proj.values[5] * 80.0f;
        const float wallDepth = projectPoint(frame.viewProj, Vec3{0, 0, -wall}).z;
        tiles.resize(2u * frame.tilesX * frame.tilesY);
        for (uint32_t y = 0; y < frame.tilesY; ++y)
            for (uint32_t x = 0; x < frame.tilesX; ++x) {
                const float d = x >= skyFrom ? 1.0f : wallDepth;
                tiles[2 * (y * frame.tilesX + x)] = d;
                tiles[2 * (y * frame.tilesX + x) + 1] = d;
            }
        frame.tiles = tiles.data();
    }
};

// Obiekt za ścianą jest zasłonięty; przed ścianą, przecinający ją, za kamerą albo poza ekranem - widoczny. Przy dużym
// ruchu kamery (paralaksa) test się poddaje i obiekt uznaje za widoczny.
void occlusionTest() {
    Setup s(20.0f, 1000);   // ściana na cały ekran
    check(std::abs(hizLinearDepth(s.frame, projectPoint(s.frame.viewProj, Vec3{0, 0, -20}).z) - 20.0f) < 0.01f,
          "głębokość z bufora -> odległość");
    check(hizOccluded(s.frame, Vec3{-1, -1, -42}, Vec3{1, 1, -40}, 0.0f), "pudełko za ścianą zasłonięte");
    check(!hizOccluded(s.frame, Vec3{-1, -1, -12}, Vec3{1, 1, -10}, 0.0f), "pudełko przed ścianą widoczne");
    check(!hizOccluded(s.frame, Vec3{-1, -1, -25}, Vec3{1, 1, -15}, 0.0f), "pudełko przecinające ścianę widoczne");
    check(!hizOccluded(s.frame, Vec3{-1, -1, 5}, Vec3{1, 1, 6}, 0.0f), "pudełko za kamerą - bez testu");
    check(!hizOccluded(s.frame, Vec3{200, -1, -42}, Vec3{202, 1, -40}, 0.0f), "pudełko poza starym ekranem - widoczne");
    // Mały ruch kamery: ściana 20, obiekt 40 - przesunięcie 0,1 to ~0,2 px różnicy, 5 jednostek - kilkadziesiąt px.
    check(hizOccluded(s.frame, Vec3{-1, -1, -42}, Vec3{1, 1, -40}, 0.1f), "mały ruch kamery - nadal zasłonięte");
    check(!hizOccluded(s.frame, Vec3{-1, -1, -42}, Vec3{1, 1, -40}, 5.0f), "duży ruch kamery - paralaksa, widoczne");
}

// Obiekt na tle nieba (kafle z głębokością 1) nigdy nie jest uznany za zasłonięty.
void skyTest() {
    Setup s(20.0f, 12);   // kafle x >= 12 to niebo
    // Pudełko na środku ekranu (kafle ~9-10), poszerzenie o kafel nie sięga nieba.
    check(hizOccluded(s.frame, Vec3{-0.5f, -0.5f, -42}, Vec3{0.5f, 0.5f, -40}, 0.0f), "środek - zasłonięte");
    // Pudełko w prawo od środka zahacza o kafle nieba.
    check(!hizOccluded(s.frame, Vec3{6.0f, -0.5f, -42}, Vec3{7.0f, 0.5f, -40}, 0.0f), "kafel z niebem - widoczne");
}

// Wynik nie może zależeć od obrotu kamery: pudełko wystające zza ściany na tle nieba jest widoczne w każdym kierunku
// patrzenia, a schowane w całości - zasłonięte. (Rozmiar na ekranie liczony z jednego elementu macierzy malał do zera
// przy kamerze patrzącej wzdłuż osi X i widoczne obiekty znikały.)
void rotatedCameraTest() {
    for (const float degrees : {0.0f, 45.0f, 80.0f, 90.0f, 135.0f, 180.0f, 270.0f}) {
        const float yaw = radians(degrees);
        const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
        const auto boxOccluded = [&](uint32_t skyFrom, float halfSize) {
            Setup s(20.0f, skyFrom);
            s.frame.viewProj = multiply(s.proj, lookAt(Vec3{0, 0, 0}, forward, Vec3{0, 1, 0}));
            const Vec3 center = forward * 45.0f, half{halfSize, halfSize, halfSize};
            return hizOccluded(s.frame, center - half, center + half, 0.0f);
        };
        // Środek ekranu to kolumna 10, pudełko o boku 10 sięga ok. 1,5 kafla dalej; niebo od kolumny 11.
        check(!boxOccluded(11, 5.0f), "obrócona kamera: pudełko wystające zza ściany jest widoczne");
        check(boxOccluded(1000, 5.0f), "obrócona kamera: pudełko schowane za ścianą jest zasłonięte");
    }
}

} // namespace

// Testy zasłaniania obiektów kaflami głębokości (render/hiz_occlusion.h) bez GPU.
int main() {
    occlusionTest();
    skyTest();
    rotatedCameraTest();
    std::printf("occlusion_tests: %s (błędów: %d)\n", failures == 0 ? "OK" : "BŁĘDY", failures);
    return failures == 0 ? 0 : 1;
}
