#pragma once
/**
 * shadow_receivers.h - "czy cień tego obiektu może paść na coś, co widać?" dla kaskady cieni słońca.
 *
 * Kwadrat kaskady jest opisany na kuli wokół wycinka widoku kamery, więc obejmuje też rogi i teren za kamerą.
 * Odbiorcy kaskady (CascadeReceivers) to dokładniejszy obszar: wycinek stożka widoku rzucony na płaszczyznę mapy
 * cieni (otoczka wypukła) i najdalszy od słońca odbiorca. SunShadowCascades buduje go co klatkę (cascadeReceivers)
 * i odrzuca nim pojedyncze paczki w cullShadowCasters; ekstrakcja - całe komórki obiektów (scene/render_cells.cpp,
 * z większym zapasem, bo ma dane z poprzedniej klatki).
 */
#include <array>
#include <cmath>
#include <algorithm>

#include "core/math.h"

namespace engine3d {

struct CascadeReceivers {
    std::array<float, 16> hull{};   // x0,y0,x1,y1,... (przeciwnie do wskazówek zegara), clip [-1,1]
    int count = 0;                  // 0 = brak (odrzucanie tylko kwadratem kaskady)
    Vec3 towardLight{};             // kierunek do słońca (jednostkowy)
    float minLightDistance = 0.0f;  // najmniejsze dot(odbiorca, towardLight) - "najgłębszy" odbiorca
};

// Czy cień prostopadłościanu (środek, połowa rozmiaru) może trafić w obszar odbiorców kaskady:
//  (1) prostokąt obiektu w x/y przestrzeni światła przecina otoczkę wycinka (test osi rozdzielających: osie x, y
//      i normalne krawędzi otoczki), zapas `margin` w jednostkach clip ([-1, 1] = cała mapa),
//  (2) obiekt nie leży w całości dalej od słońca niż najdalszy odbiorca (cień pada od słońca, nie w jego stronę);
//      depthSlack - zapas tej odległości w jednostkach świata.
// Brak otoczki (count < 3) - zawsze true.
[[nodiscard]] inline bool shadowReachesReceivers(const Vec3& center, const Vec3& extent, const Matrix4& lightViewProj,
                                                 const CascadeReceivers& r, float margin, float depthSlack = 0.0f) {
    if (r.count < 3) return true;
    const Vec3& L = r.towardLight;
    const float reach = std::abs(L.x) * extent.x + std::abs(L.y) * extent.y + std::abs(L.z) * extent.z;
    if (dot(center, L) + reach + depthSlack < r.minLightDistance) return false;   // cały "pod" najgłębszym odbiorcą
    const auto& m = lightViewProj.values;
    const float x = m[0] * center.x + m[4] * center.y + m[8] * center.z + m[12];
    const float y = m[1] * center.x + m[5] * center.y + m[9] * center.z + m[13];
    const float ex = std::abs(m[0]) * extent.x + std::abs(m[4]) * extent.y + std::abs(m[8]) * extent.z + margin;
    const float ey = std::abs(m[1]) * extent.x + std::abs(m[5]) * extent.y + std::abs(m[9]) * extent.z + margin;
    // Osie x i y: prostokąt otoczki.
    float hx0 = r.hull[0], hx1 = r.hull[0], hy0 = r.hull[1], hy1 = r.hull[1];
    for (int k = 1; k < r.count; ++k) {
        hx0 = std::min(hx0, r.hull[2 * k]);
        hx1 = std::max(hx1, r.hull[2 * k]);
        hy0 = std::min(hy0, r.hull[2 * k + 1]);
        hy1 = std::max(hy1, r.hull[2 * k + 1]);
    }
    if (x - ex > hx1 || x + ex < hx0 || y - ey > hy1 || y + ey < hy0) return false;
    // Normalne krawędzi otoczki (przeciwnie do wskazówek zegara - wnętrze po lewej, normalna zewnętrzna (dy, -dx)):
    // prostokąt w całości po zewnętrznej stronie którejś krawędzi = rozdzielone. Normalne nie są jednostkowe,
    // więc zapas margin działa tu w przybliżeniu (przez ex, ey) - wystarczy, bo i tak jest już w ex, ey.
    for (int k = 0; k < r.count; ++k) {
        const int n = (k + 1) % r.count;
        const float ax = r.hull[2 * k], ay = r.hull[2 * k + 1];
        const float nx = r.hull[2 * n + 1] - ay, ny = -(r.hull[2 * n] - ax);
        // Najbliższy krawędzi punkt prostokąta (najmniejsza wartość rzutu na normalną).
        const float nearest = nx * (x - ax) + ny * (y - ay) - std::abs(nx) * ex - std::abs(ny) * ey;
        if (nearest > 0.0f) return false;
    }
    return true;
}

// Czy odbiorcy `inner` mieszczą się w obszarze `outer` (oba w przestrzeni tej samej macierzy światła): każdy
// wierzchołek otoczki inner leży w otoczce outer poszerzonej o margin (jednostki clip) i inner nie sięga głębiej od
// słońca niż outer. Prawda = mapa cieni zrobiona dla outer ma już casterów wszystkich odbiorców inner - można jej
// użyć jeszcze raz (dalekie kaskady odświeżane co kilka klatek, sun_shadow_cascades.cpp).
[[nodiscard]] inline bool receiversInside(const CascadeReceivers& inner, const CascadeReceivers& outer, float margin) {
    if (inner.count < 3 || outer.count < 3) return false;
    if (inner.minLightDistance < outer.minLightDistance) return false;
    for (int i = 0; i < inner.count; ++i) {
        const float px = inner.hull[2 * i], py = inner.hull[2 * i + 1];
        for (int k = 0; k < outer.count; ++k) {
            const int n = (k + 1) % outer.count;
            const float ax = outer.hull[2 * k], ay = outer.hull[2 * k + 1];
            const float nx = outer.hull[2 * n + 1] - ay, ny = -(outer.hull[2 * n] - ax);   // normalna zewnętrzna
            const float len = std::sqrt(nx * nx + ny * ny);
            if (len < 1e-9f) continue;
            if ((nx * (px - ax) + ny * (py - ay)) / len > margin) return false;
        }
    }
    return true;
}

} // namespace engine3d
