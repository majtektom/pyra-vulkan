#pragma once

/**
 * sun_shadow_cascades.h - gdzie "patrzą" mapy cieni słońca. Sama matematyka: bez Vulkana, z testami bez okna
 * (tests/shadow_math_tests.cpp). Rysowaniem map zajmuje się renderer_shadow_pass.cpp.
 *
 * Słońce oświetla cały świat, a mapa cieni ma stałą liczbę tekseli. Gdyby jedna mapa objęła wszystko, cień pod stopami
 * byłby plamą. Dlatego widok kamery dzielimy wzdłuż głębokości na kaskady: bliska obejmuje mały obszar (ostre cienie),
 * daleka duży. W klatce:
 *   1. visibleDepthRange - na jakich odległościach kamera w ogóle coś widzi (kaskady nie marnują się na pustkę),
 *   2. beginFrame        - granice kaskad (splitDepth),
 *   3. aim               - macierz każdej kaskady i jej odbiorcy (co kaskada naprawdę oświetla - shadow_receivers.h),
 *                          a dla dalekich także decyzja, czy mapa z poprzedniej klatki wystarczy (reused).
 */
#include "core/math.h"
#include "render/shadow_layout.h"
#include "render/shadow_receivers.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace engine3d {

struct RenderPacket;
struct RenderView;

// Przedział głębokości (odległości od płaszczyzny kamery).
struct DepthRange {
    float nearest = 0.0f, farthest = 0.0f;
};

// Zakres głębokości, w którym kamera widzi geometrię - z granic paczek, które mogą być w kadrze (siatki, węzły terenu).
// Pusty wynik - w kadrze nie ma nic z granicami.
[[nodiscard]] std::optional<DepthRange> visibleDepthRange(std::span<const RenderPacket> packets, const RenderView& view);

// 8 narożników bryły widzenia w świecie: 0-3 bliska płaszczyzna, 4-7 daleka (i + 4 leży na tym samym promieniu co i).
[[nodiscard]] std::array<Vec3, 8> cameraFrustumCorners(const Matrix4& invViewProj);

class SunShadowCascades {
public:
    // Ustawienia ENGINE_SHADOW_FAR_INTERVAL i ENGINE_SHADOW_RECEIVER_CULL (porównania).
    SunShadowCascades();

    // Zasięg cieni od kamery, odległość początku kaskad (0 - dobiera się do widocznej geometrii) i podział:
    // 0 - równy, 1 - logarytmiczny (bliskie kaskady dużo mniejsze).
    void configure(float reach, float startDistance, float splitLambda);
    void setCount(uint32_t count);                    // kaskady w użyciu, 1..kShadowCascades (preset jakości)
    void setFarInterval(uint32_t frames) { farInterval_ = frames; }   // co ile klatek rysować dalekie kaskady (1 - zawsze)
    [[nodiscard]] uint32_t count() const { return count_; }
    [[nodiscard]] float reach() const { return reach_; }

    // Widoczny zakres głębokości tej klatki, wygładzany w czasie (nullopt - kaskady liczą się od kamery).
    void setVisibleRange(const std::optional<DepthRange>& range);
    // Granice kaskad dla kamery tej klatki; corners - cameraFrustumCorners.
    void beginFrame(const RenderView& view, const std::array<Vec3, 8>& corners);
    // Macierze i odbiorcy kaskad dla kierunku DO słońca; wołać, gdy mapy cieni będą w tej klatce rysowane.
    void aim(const Vec3& towardSun);
    // W tej klatce słońce nie rzuca cieni: mapy dalekich kaskad się zestarzeją, nie wolno ich potem użyć ponownie.
    void skip();

    // Dalsza granica kaskady (głębokość widoku) - shader wybiera nią kaskadę.
    [[nodiscard]] float splitDepth(uint32_t cascade) const { return splits_[cascade]; }
    // Macierz, którą czytać mapę kaskady (dla mapy użytej ponownie - ta, z którą ją narysowano).
    [[nodiscard]] const Matrix4& matrix(uint32_t cascade) const { return matrices_[cascade]; }
    // Macierz, jaką kaskada miałaby świeżo narysowana - dla odrzucania komórek w następnej klatce.
    [[nodiscard]] const Matrix4& freshMatrix(uint32_t cascade) const { return freshMatrices_[cascade]; }
    // Odbiorcy kaskady do odrzucania rzucających cień; pusty zestaw, gdy odrzucanie wyłączono zmienną.
    [[nodiscard]] const CascadeReceivers& receivers(uint32_t cascade) const;
    // Czy kaskada zostaje z poprzedniego rysowania (jej warstwy mapy nie wolno wtedy czyścić).
    [[nodiscard]] bool reused(uint32_t cascade) const { return reused_[cascade]; }
    // Zapas dla kaskady, której mapa ma posłużyć przez kilka klatek: wokół odbiorców (jednostki clip) i w głębokości
    // (jednostki świata). 0 dla pozostałych.
    [[nodiscard]] float reuseMargin(uint32_t cascade) const;
    [[nodiscard]] float reuseDepthSlack(uint32_t cascade) const;

private:
    [[nodiscard]] float depthToT(float depth) const;
    // Kaskady, które wolno rysować rzadziej: najdalsza, a przy czterech także przedostatnia. Bliższe pokazują ruch postaci
    // tuż przy kamerze - spóźniony cień byłoby widać.
    [[nodiscard]] bool canReuse(uint32_t cascade) const { return cascade > 0 && (cascade + 1 == count_ || cascade >= 2); }
    void tryReuse(uint32_t cascade, const Vec3& towardSun, float receiverNear);

    // Daleka kaskada z ostatniego rysowania: macierz, obszar odbiorców i kierunek słońca, dla których powstała.
    struct FarMap {
        bool valid = false;
        uint32_t cascadeCount = 0;
        uint32_t age = 0;          // ile klatek z rzędu użyto jej ponownie
        Matrix4 matrix{};
        CascadeReceivers receivers;
        Vec3 towardSun{};
    };

    // Ustawienia.
    float reach_ = 100.0f;
    float startDistance_ = 0.0f;
    float splitLambda_ = 0.6f;
    uint32_t count_ = kShadowCascades;
    uint32_t farInterval_ = 2;
    bool receiverCull_ = true;

    // Widoczna geometria: czy zakres pochodzi z tej klatki i czy jest od czego wygładzać.
    DepthRange visible_;
    bool visibleValid_ = false;
    bool visibleSmoothed_ = false;

    // Kamera klatki: narożniki przycięte do zasięgu cieni i głębokości ich płaszczyzn.
    std::array<Vec3, 8> corners_{};
    float nearDepth_ = 0.0f, farDepth_ = 1.0f;

    // Kaskady klatki.
    float splitStart_ = 0.0f;
    std::array<float, kShadowCascades> splits_{};
    std::array<Matrix4, kShadowCascades> matrices_{};
    std::array<Matrix4, kShadowCascades> freshMatrices_{};
    std::array<CascadeReceivers, kShadowCascades> receivers_{};
    std::array<FarMap, kShadowCascades> farMaps_{};
    std::array<bool, kShadowCascades> reused_{};
};

}  // namespace engine3d
