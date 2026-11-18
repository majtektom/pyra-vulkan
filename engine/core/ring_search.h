#pragma once

#include <algorithm>
#include <cmath>

#include "core/math.h"

namespace engine3d {

/**
 * @brief Przeszukiwanie okolicy punktu pierścieniami - od najbliższego miejsca na zewnątrz.
 *
 * Typowe w grach: "postaw budynek / flagę / jednostkę możliwie blisko środka". Pierścienie mają promienie
 * minR, minR + ringStep, ... aż do maxR; na każdym leżą punkty co ok. pointSpacing (8..48 punktów,
 * promień < 1 = sam środek). Kolejne pierścienie są obrócone o złoty kąt, żeby punkty nie układały się w
 * jedną linię. Wynik jest deterministyczny (bez losowania), więc to samo zapytanie daje to samo miejsce.
 *
 *   searchRings(center, 0.0f, 40.0f, 8.0f, 10.0f, [&](const Vec3& p) {
 *       if (!canPlace(p)) return false;   // szukaj dalej
 *       place(p);
 *       return true;                      // znalezione - koniec
 *   });
 *
 * visit(p) zwraca true, gdy szukanie ma się skończyć. Funkcja zwraca true, jeśli visit przerwało szukanie.
 * Współrzędna Y punktów = center.y (wysokość terenu ustala wywołujący).
 */
template <class Visit>
bool searchRings(const Vec3& center, float minR, float maxR, float ringStep, float pointSpacing, Visit&& visit) {
    constexpr float kGoldenAngle = 2.39996f;
    int ring = 0;
    for (float r = minR; r <= maxR + 0.01f; r += ringStep, ++ring) {
        const int samples = r < 1.0f ? 1 : std::clamp(static_cast<int>(2.0f * PI * r / pointSpacing), 8, 48);
        const float start = static_cast<float>(ring) * kGoldenAngle;
        for (int k = 0; k < samples; ++k) {
            const float a = start + static_cast<float>(k) * 2.0f * PI / static_cast<float>(samples);
            if (visit(Vec3{center.x + std::cos(a) * r, center.y, center.z + std::sin(a) * r})) return true;
        }
    }
    return false;
}

} // namespace engine3d
