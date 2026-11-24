#pragma once
/**
 * gjk.h - odległość dwóch brył wypukłych: GJK.
 *
 * Bryła wypukła = "rdzeń" (zbiór punktów: 1 - kula, 2 - kapsuła, 8 - pudło, n - otoczka, 3 - trójkąt)
 * powiększony o promień. Jedyne, czego algorytmy potrzebują od bryły, to PUNKT PODPARCIA: najdalszy
 * punkt w danym kierunku. Dzięki temu ten sam kod działa dla każdej pary kształtów wypukłych.
 *
 * GJK (Gilbert-Johnson-Keerthi): dwie bryły A i B się przenikają <=> różnica Minkowskiego A - B
 * (wszystkie wektory a - b) zawiera początek układu. GJK buduje w A - B coraz mniejszy sympleks (punkt,
 * odcinek, trójkąt, czworościan) najbliższy początkowi: w każdym kroku idzie w stronę początku, pyta o
 * punkt podparcia i odrzuca zbędne wierzchołki. Kończy, gdy nie da się podejść bliżej - wtedy
 * odległość rdzeni to długość najbliższego punktu, a punkty najbliższe na A i B wynikają z wag
 * barycentrycznych sympleksu. Gdy sympleks obejmie początek - rdzenie się przenikają.
 *
 * Gdy rdzenie się przenikają, GJK mówi tylko "tak". Głębokość i kierunek wypchnięcia liczy collision.cpp:
 * dla wielościanów (pudło, otoczka, trójkąt) metodą osi rozdzielających (SAT), a dla kuli / kapsuły w
 * otoczce - z najpłytszej ściany. (Ogólna metoda to EPA - "pompowanie" wielościanu w różnicy Minkowskiego;
 * przy bryłach bardzo różnej wielkości, np. podłoga 100 m i kamień 1 m, bywa niestabilna numerycznie.)
 */
#include "physics/physics_types.h"

namespace engine3d::physics {

// Rdzeń bryły wypukłej: punkty w układzie bryły + położenie i obrót + promień (kula, kapsuła).
struct ConvexCore {
    Vec3 position{};
    Quaternion orientation{0.0f, 0.0f, 0.0f, 1.0f};
    const Vec3* points = nullptr;
    int count = 0;
    float radius = 0.0f;

    // Najdalszy punkt rdzenia w kierunku dir (świat).
    [[nodiscard]] Vec3 support(const Vec3& dir) const;
};

struct GjkResult {
    bool overlap = false;   // rdzenie się przenikają (odległość i punkty bez znaczenia)
    float distance = 0.0f;  // odległość rdzeni (bez promieni)
    Vec3 pointA{}, pointB{};// najbliższe punkty rdzeni
};

GjkResult gjkDistance(const ConvexCore& a, const ConvexCore& b);

} // namespace engine3d::physics
