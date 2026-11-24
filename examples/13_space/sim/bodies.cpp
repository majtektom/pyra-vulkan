// Dane układu planetarnego i ruch ciał po orbitach kołowych.
#include "sim/bodies.h"

#include <algorithm>
#include <cmath>

#include "sim/planet_terrain.h"

namespace space {

double CelestialBody::density(double altitude) const {
    if (atmosphere.height <= 0.0 || altitude >= atmosphere.height) return 0.0;
    return atmosphere.seaDensity * std::exp(-std::max(0.0, altitude) / atmosphere.scaleHeight);
}

double CelestialBody::pressure(double altitude) const {
    if (atmosphere.height <= 0.0 || altitude >= atmosphere.height) return 0.0;
    return atmosphere.seaPressure * std::exp(-std::max(0.0, altitude) / atmosphere.scaleHeight);
}

SolarSystem::SolarSystem() {
    CelestialBody star;
    star.name = "Zorza";
    star.mu = 1.6e14;
    star.radius = 6.0e5;
    star.soi = 1e15;
    star.color = {1.0f, 0.9f, 0.55f};

    CelestialBody home;
    home.name = "Modra";
    home.parent = kStar;
    home.radius = 200000.0;
    home.mu = 9.81 * home.radius * home.radius;
    home.orbitRadius = 4.0e7;
    home.maxTerrain = 5000.0;
    home.atmosphere = {32000.0, 4000.0, 1.2, 1.0};
    home.terrain = TerrainKind::Home;
    home.color = {0.35f, 0.65f, 1.0f};

    CelestialBody moon;
    moon.name = "Perła";
    moon.parent = kHome;
    moon.radius = 50000.0;
    moon.mu = 1.4 * moon.radius * moon.radius;
    moon.orbitRadius = 1.6e6;
    moon.phase0 = 2.0;
    moon.maxTerrain = 3500.0;
    moon.terrain = TerrainKind::Moon;
    moon.color = {0.8f, 0.8f, 0.78f};

    CelestialBody target;
    target.name = "Rdza";
    target.parent = kStar;
    target.radius = 100000.0;
    target.mu = 3.5 * target.radius * target.radius;
    target.orbitRadius = 6.2e7;
    target.maxTerrain = 5500.0;
    // Rzadka atmosfera: barwi niebo, lekko hamuje, ale spadochron tu nie wystarczy - lądujemy na silniku.
    target.atmosphere = {22000.0, 3500.0, 0.018, 0.012};
    target.terrain = TerrainKind::Rust;
    target.color = {0.95f, 0.5f, 0.28f};

    // Planeta wewnętrzna: mała, bez powietrza, z zastygłą lawą. Lądujemy na silniku.
    CelestialBody inner;
    inner.name = "Żar";
    inner.parent = kStar;
    inner.radius = 110000.0;
    inner.mu = 4.5 * inner.radius * inner.radius;
    inner.orbitRadius = 2.4e7;
    inner.maxTerrain = 3500.0;
    inner.terrain = TerrainKind::Lava;
    inner.color = {1.0f, 0.62f, 0.22f};

    // Maleńki księżyc: grawitacja 12 razy słabsza niż na Modrej, strefa wpływu tylko 3 promienie.
    CelestialBody ash;
    ash.name = "Popiół";
    ash.parent = kInner;
    ash.radius = 25000.0;
    ash.mu = 0.8 * ash.radius * ash.radius;
    ash.orbitRadius = 5.0e5;
    ash.phase0 = 0.7;
    ash.maxTerrain = 1000.0;
    ash.terrain = TerrainKind::Ash;
    ash.color = {0.62f, 0.56f, 0.52f};

    bodies_ = {star, home, moon, target, inner, ash};
    for (auto& b : bodies_) {
        if (b.parent < 0) continue;
        const CelestialBody& p = bodies_[static_cast<size_t>(b.parent)];
        b.angularSpeed = std::sqrt(p.mu / (b.orbitRadius * b.orbitRadius * b.orbitRadius));
        b.soi = b.orbitRadius * std::pow(b.mu / p.mu, 0.4);   // promień strefy wpływu (Laplace)
    }
    // Pora dnia: planety się nie obracają wokół osi (dla prostoty), więc dzień zależy od miejsca na orbicie. Ustawiamy
    // planetę domową tak, żeby nad wyrzutnią był ranek - słońce ok. 45 st. nad wschodnim horyzontem.
    const DVec3 site = PlanetTerrain(bodies_[kHome]).launchDir();
    bodies_[kHome].phase0 = std::atan2(-site.z, site.x) + 0.8 - kPi;
    // Faza celów: okno startowe (przelot po elipsie Hohmanna) wypada zadany czas po starcie gry - na Rdzę ok. 3 h, na Żar ok. 2 h.
    const auto openWindow = [&](int body, double waitSeconds) {
        const double a1 = bodies_[kHome].orbitRadius, a2 = bodies_[static_cast<size_t>(body)].orbitRadius;
        const double transferAngle = kPi * (1.0 - std::pow((a1 + a2) / (2.0 * a2), 1.5));   // wyprzedzenie celu w oknie (ujemne - cel z tyłu)
        const double relative = bodies_[kHome].angularSpeed - bodies_[static_cast<size_t>(body)].angularSpeed;
        bodies_[static_cast<size_t>(body)].phase0 = bodies_[kHome].phase0 + transferAngle + relative * waitSeconds;
    };
    openWindow(kTarget, 3.0 * 3600.0);
    openWindow(kInner, 2.0 * 3600.0);
}

OrbitState SolarSystem::relativeState(int i, double t) const {
    const CelestialBody& b = body(i);
    if (b.parent < 0) return {};
    // Kąt rośnie tak, żeby moment pędu patrzył w +Y (północ): r x v = +Y.
    const double ang = std::fmod(b.phase0 + b.angularSpeed * t, 2.0 * kPi);
    const double c = std::cos(ang), s = std::sin(ang), v = b.angularSpeed * b.orbitRadius;
    return {{c * b.orbitRadius, 0.0, -s * b.orbitRadius}, {-s * v, 0.0, -c * v}};
}

OrbitState SolarSystem::absoluteState(int i, double t) const {
    OrbitState s;
    for (int k = i; k >= 0 && body(k).parent >= 0; k = body(k).parent) {
        const OrbitState rel = relativeState(k, t);
        s.r += rel.r;
        s.v += rel.v;
    }
    return s;
}

OrbitState SolarSystem::convert(const OrbitState& s, int from, int to, double t) const {
    if (from == to) return s;
    const OrbitState a = absoluteState(from, t), b = absoluteState(to, t);
    return {s.r + a.r - b.r, s.v + a.v - b.v};
}

} // namespace space
