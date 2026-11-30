// Punkt Lagrange'a L1 (opis w lagrange.h).
#include "sim/lagrange.h"

#include <cmath>

namespace space {

OrbitState lagrangeL1(const SolarSystem& system, int moon, double t) {
    const OrbitState m = system.relativeState(moon, t);
    const double muPlanet = system.body(system.body(moon).parent).mu, muMoon = system.body(moon).mu;
    // Równowaga w jednostkach odległości księżyca (R = 1, w^2 = (mu_p + mu_k) / R^3 z prawa Keplera): położenie L1 jako ułamek x
    // drogi do księżyca zależy tylko od stosunku mas. Bisekcja (po stronie planety przeważa planeta, tuż przy księżycu - on).
    // Wyraz +muMoon: księżyc ciągnie też planetę, a liczymy względem niej (układ planety przyspiesza w stronę księżyca).
    double lo = 0.5, hi = 0.9999;
    for (int k = 0; k < 100; ++k) {
        const double x = 0.5 * (lo + hi);
        const double f = muPlanet / (x * x) - muMoon / ((1.0 - x) * (1.0 - x)) + muMoon - (muPlanet + muMoon) * x;
        (f > 0.0 ? lo : hi) = x;
    }
    const double x = 0.5 * (lo + hi);
    // L1 leży zawsze w tym samym ułamku drogi do księżyca: obiega planetę razem z nim. Orbita księżyca jest lekko eliptyczna
    // (pływ Zorzy) - punkt "oddycha" razem z nią; w ruchu po elipsie to nadal punkt równowagi (zagadnienie eliptyczne 3 ciał).
    return {m.r * x, m.v * x};
}

OrbitState relativeToL1(const SolarSystem& system, const OrbitState& ship, int body, int moon, double t) {
    const int planet = system.body(moon).parent;
    const OrbitState s = system.convert(ship, body, planet, t);
    const OrbitState p = lagrangeL1(system, moon, t);
    return {s.r - p.r, s.v - p.v};
}

} // namespace space
