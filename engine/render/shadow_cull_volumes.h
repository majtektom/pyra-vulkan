#pragma once

/**
 * shadow_cull_volumes.h - obszary cieni przekazywane z renderera do ekstrakcji sceny (RenderExtractionSystem).
 */
#include "core/math.h"
#include "render/shadow_receivers.h"

#include <cmath>
#include <utility>
#include <vector>

namespace engine3d {

/**
 * Obszary, z których obiekt może rzucić cień widoczny w kadrze - z poprzedniej klatki (kaskady liczy render,
 * po ekstrakcji paczek). RenderExtractionSystem odrzuca nimi całe komórki obiektów poza kadrem.
 * valid = false (pierwsza klatka, zmiana sceny): nie wiadomo - wszystko może rzucać cień.
 */
struct ShadowCullVolumes {
    bool valid = false;
    bool shadowsEnabled = true;
    std::vector<Matrix4> sunCascades;                 // widok-projekcja kaskad słońca (ortho, x/y w [-1, 1])
    std::vector<CascadeReceivers> sunReceivers;       // obszar odbiorców każdej kaskady (shadow_receivers.h)
    std::vector<std::pair<Vec3, float>> localLights;  // światła lokalne z cieniem: pozycja i zasięg mapy cieni
    // Śledzenie promieni włączone: komórki poza kadrem bliżej kamery niż ten promień idą do BVH (odbicia, oświetlenie
    // i cienie RT widzą też to, czego nie ma w kadrze). 0 - RT wyłączone.
    float rayTracingReach = 0.0f;
    // Kamera, dla której policzono odbiorców - po dużym ruchu (szybki obrót myszą) obszar odbiorców jest
    // nieaktualny i ekstrakcja testuje wtedy same kwadraty kaskad (receiversUsable).
    Matrix4 cameraView{};

    // Czy obszar odbiorców z poprzedniej klatki pasuje do bieżącej kamery: obrót o najwyżej ok. 3 stopnie
    // i przesunięcie o najwyżej 2% szerokości najmniejszej kaskady.
    [[nodiscard]] bool receiversUsable(const Matrix4& currentView) const {
        if (!valid || sunCascades.empty()) return false;
        const auto& a = cameraView.values;
        const auto& b = currentView.values;
        // Kolumna 2 macierzy widoku (wiersz "do tyłu" kamery w świecie) - kosinus kąta między kierunkami patrzenia.
        const float cosAngle = a[2] * b[2] + a[6] * b[6] + a[10] * b[10];
        if (cosAngle < 0.9986f) return false;   // cos(3 stopnie)
        // Pozycja kamery: -R^T * t z macierzy widoku.
        auto position = [](const std::array<float, 16>& m) {
            return Vec3{-(m[0] * m[12] + m[1] * m[13] + m[2] * m[14]), -(m[4] * m[12] + m[5] * m[13] + m[6] * m[14]),
                        -(m[8] * m[12] + m[9] * m[13] + m[10] * m[14])};
        };
        const auto& c0 = sunCascades[0].values;
        const float width0 = 2.0f / std::max(std::sqrt(c0[0] * c0[0] + c0[4] * c0[4] + c0[8] * c0[8]), 1e-6f);
        return length(position(a) - position(b)) <= 0.02f * width0;
    }
};

}  // namespace engine3d
