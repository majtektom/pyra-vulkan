#pragma once
/**
 * hiz_occlusion.h - "czy ten obiekt na pewno jest zasłonięty?" z głębokości narysowanej klatkę (kilka klatek) temu.
 *
 * Po G-Bufferze compute shader (engine/shaders/occlusion/depth_tiles.slang) dzieli ekran na kafle 16 x 16 pikseli
 * i zapisuje dla każdego najbliższą i najdalszą głębokość. CPU czyta te liczby z ukończonej klatki i przed
 * rysowaniem G-Buffera sprawdza każdą paczkę: jeśli najbliższy punkt jej pudełka jest dalej niż NAJDALSZY piksel
 * w każdym kaflu, który pudełko zakrywa, to wszystko, co tam narysowano, leży przed obiektem - obiektu nie widać
 * (drzewa za wzgórzem, domy za innymi domami). Taki obiekt nie idzie do G-Buffera (cień nadal rzuca).
 *
 * Głębokość jest stara (od 1 do 3 klatek - tyle trwa praca GPU w locie), a kamera mogła się ruszyć. Dlatego:
 *  - pudełko rzutujemy STARĄ macierzą (tą, z którą narysowano głębokość) - test jest spójny z danymi,
 *  - prostokąt pudełka poszerzamy o jeden kafel z każdej strony,
 *  - przesunięcie kamery o d przesuwa na ekranie bliską zasłonę względem dalszego obiektu o
 *    d * f * (1/z_zasłony - 1/z_obiektu) pikseli (paralaksa; f - ogniskowa w pikselach). Gdy to więcej niż
 *    poszerzenie, zasłona mogła się "odsunąć" - obiekt uznajemy za widoczny. Obrót kamery przesuwa wszystko
 *    jednakowo (bez względu na odległość), więc nie psuje testu, dopóki pudełko było całe na starym ekranie.
 * Błąd w drugą stronę (obiekt niepotrzebnie narysowany) nic nie psuje - test jest zachowawczy.
 */
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/math.h"

namespace engine3d {

// Głębokość kafli jednej klatki i parametry kamery, z którą ją narysowano.
struct HiZFrame {
    static constexpr uint32_t kTilePixels = 16;   // bok kafla (= rozmiar grupy wątków w depth_tiles.slang)

    const float* tiles = nullptr;   // na kafel 2 liczby: najdalsza i najbliższa głębokość (0 = blisko, 1 = daleko)
    uint32_t tilesX = 0, tilesY = 0;
    uint32_t width = 0, height = 0; // ekran w pikselach
    Matrix4 viewProj{};
    float projA = 0.0f, projB = 0.0f;   // z macierzy rzutu: odległość t = projB / (projA - głębokość)
    float focalPixels = 0.0f;           // ogniskowa w pikselach (pionowo)
    Vec3 cameraPosition{};
};

// Odległość od kamery (wzdłuż osi widoku) dla głębokości z bufora (perspektywa Vulkan, 0..1).
[[nodiscard]] inline float hizLinearDepth(const HiZFrame& f, float depth) {
    return f.projB / std::max(f.projA - depth, 1e-12f);
}

// true = pudełko (boundsMin, boundsMax) na pewno zasłonięte w klatce `f`, przy kamerze przesuniętej od tamtej
// klatki o `cameraMove` jednostek. maxTiles - większe prostokąty (obiekt zajmuje pół ekranu) od razu "widoczne".
[[nodiscard]] inline bool hizOccluded(const HiZFrame& f, const Vec3& boundsMin, const Vec3& boundsMax,
                                      float cameraMove, uint32_t maxTiles = 1024) {
    if (!f.tiles || f.tilesX == 0 || f.tilesY == 0) return false;
    // Kula opisana na pudełku - jeden rzut środka zamiast ośmiu rogów (test idzie dla tysięcy paczek na klatkę).
    const Vec3 c = (boundsMin + boundsMax) * 0.5f;
    const float r = length(boundsMax - boundsMin) * 0.5f;
    const float* m = f.viewProj.values.data();
    const float cx = m[0] * c.x + m[4] * c.y + m[8] * c.z + m[12];
    const float cy = m[1] * c.x + m[5] * c.y + m[9] * c.z + m[13];
    const float t = m[3] * c.x + m[7] * c.y + m[11] * c.z + m[15];   // odległość środka wzdłuż osi widoku
    const float tNear = t - r;
    if (tNear <= 1e-2f) return false;   // kula sięga kamery / płaszczyzny bliskiej - nie zgadujemy
    const float invT = 1.0f / t;
    const float ndcX = cx * invT, ndcY = cy * invT;
    // Promień obrazu kuli na ekranie (z zapasem): punkt kuli najdalej od środka obrazu leży najwyżej o
    // r * f / (t - r) * (1 + |X/t|) pikseli od obrazu środka (f - ogniskowa w pikselach, X/t - odchylenie od osi).
    // Ogniskowe w jednostkach NDC to DŁUGOŚCI wierszy x i y macierzy: obrót kamery rozkłada je na trzy elementy, więc sam
    // m[0] malałby do zera przy kamerze patrzącej wzdłuż osi X, a widoczne obiekty wychodziłyby za małe i "zasłonięte".
    const float sx = std::sqrt(m[0] * m[0] + m[4] * m[4] + m[8] * m[8]);
    const float sy = std::sqrt(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]);
    const float halfW = 0.5f * static_cast<float>(f.width), halfH = 0.5f * static_cast<float>(f.height);
    const float grow = r / tNear;
    const float radiusX = grow * sx * halfW * (1.0f + std::abs(ndcX) / sx);
    const float radiusY = grow * sy * halfH * (1.0f + std::abs(ndcY) / sy);
    const float px = (ndcX * 0.5f + 0.5f) * static_cast<float>(f.width);
    const float py = (ndcY * 0.5f + 0.5f) * static_cast<float>(f.height);
    const float minX = px - radiusX, maxX = px + radiusX, minY = py - radiusY, maxY = py + radiusY;
    const float nearestDepth = f.projA - f.projB / tNear;   // głębokość najbliższego punktu kuli
    // Kula musi leżeć cała na starym ekranie - spoza niego nie mamy danych.
    if (minX < 0.0f || minY < 0.0f || maxX >= static_cast<float>(f.width) || maxY >= static_cast<float>(f.height))
        return false;
    if (nearestDepth <= 0.0f) return false;

    const int tile = static_cast<int>(HiZFrame::kTilePixels);
    const int x0 = std::max(static_cast<int>(minX) / tile - 1, 0);
    const int y0 = std::max(static_cast<int>(minY) / tile - 1, 0);
    const int x1 = std::min(static_cast<int>(maxX) / tile + 1, static_cast<int>(f.tilesX) - 1);
    const int y1 = std::min(static_cast<int>(maxY) / tile + 1, static_cast<int>(f.tilesY) - 1);
    if (static_cast<uint32_t>((x1 - x0 + 1) * (y1 - y0 + 1)) > maxTiles) return false;

    float nearestOccluder = 1.0f;
    for (int y = y0; y <= y1; ++y) {
        const float* row = f.tiles + 2u * (static_cast<uint32_t>(y) * f.tilesX);
        for (int x = x0; x <= x1; ++x) {
            if (row[2 * x] >= nearestDepth) return false;   // w tym kaflu coś leży za obiektem (albo niebo)
            nearestOccluder = std::min(nearestOccluder, row[2 * x + 1]);
        }
    }
    // Paralaksa po ruchu kamery: najbliższa zasłona w okolicy przesuwa się względem obiektu najwięcej.
    if (cameraMove > 0.0f) {
        const float occluderDistance = hizLinearDepth(f, nearestOccluder);
        const float objectDistance = tNear;
        const float shift = cameraMove * f.focalPixels * (1.0f / std::max(occluderDistance, 1e-3f) - 1.0f / objectDistance);
        if (shift > 0.75f * static_cast<float>(HiZFrame::kTilePixels)) return false;
    }
    return true;
}

} // namespace engine3d
