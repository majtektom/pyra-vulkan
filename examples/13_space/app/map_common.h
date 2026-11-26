#pragma once
// Wspólne dla mapy i edytora manewrów (tylko pliki app_map*.cpp): kolory, rysowanie odcinków toru po kącie.
#include <cmath>

#include "app/space_app.h"

namespace space::mapdetail {

inline constexpr double kMapFov = 0.8;
inline const Color kPathColor{0.35f, 0.85f, 1.0f, 0.95f}, kPlanColor{1.0f, 0.72f, 0.25f, 0.95f}, kTextColor{0.92f, 0.95f, 1.0f, 1.0f}, kDimColor{0.62f, 0.69f, 0.78f, 1.0f};
// Kolory kolejnych odcinków toru (po zmianie strefy wpływu inny).
inline const Color kSegColors[4] = {{0.35f, 0.85f, 1.0f, 0.95f}, {0.65f, 1.0f, 0.45f, 0.95f}, {1.0f, 0.6f, 0.9f, 0.95f}, {1.0f, 0.85f, 0.4f, 0.95f}};

// Anomalia prawdziwa na końcu odcinka, "rozwinięta" (rośnie od początku).
inline void anomalyRange(const TrajectorySegment& seg, double& nu0, double& nu1) {
    nu0 = seg.elements.trueAnomaly;
    if (seg.elements.closed() && seg.tEnd - seg.tStart >= seg.elements.period * 0.999) {
        nu1 = nu0 + 2.0 * kPi;
        return;
    }
    nu1 = computeElements(seg.at(seg.tEnd), seg.elements.mu).trueAnomaly;
    if (seg.elements.closed()) {
        // Koniec odcinka mógł wypaść o ułamek obiegu dalej; elementy kołowe mają perycentrum nieokreślone - liczymy kąt wprost.
        const DVec3 a = seg.start.r, b = seg.at(seg.tEnd).r;
        double d = std::atan2(dot(cross(a, b), normalize(seg.elements.h)), dot(a, b));
        if (d <= 0.0) d += 2.0 * kPi;
        nu1 = nu0 + d;
    } else if (nu1 < nu0) {
        nu1 = nu0;
    }
}

// Chwila, w której statek jest w punkcie o anomalii nu ("rozwiniętej", rosnącej od początku odcinka).
inline double timeAtAnomaly(const TrajectorySegment& seg, double nu) {
    const OrbitElements& el = seg.elements;
    double t = -timeFromPeriapsis(el, el.trueAnomaly);
    if (el.closed()) {
        const double part = std::remainder(nu, 2.0 * kPi);
        t += timeFromPeriapsis(el, part) + std::round((nu - part) / (2.0 * kPi)) * el.period;
    } else {
        t += timeFromPeriapsis(el, nu);
    }
    return seg.tStart + t;
}

} // namespace space::mapdetail
