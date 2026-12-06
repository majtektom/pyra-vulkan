// Grawitacja wszystkich ciał metodą Encke'a (opis w gravity.h).
#include "sim/gravity.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace space {

namespace {

constexpr int kMaxBodies = 16;
// Ułamki skal czasu na jeden krok (dobrane testem dokładności w space_tests.cpp: gravityTests).
constexpr double kOrbitFraction = 0.05;   // czasu sqrt(r^3/mu) wokół ciała odniesienia (ok. 1/125 obiegu)
constexpr double kNearFraction = 0.05;    // tego samego czasu dla bliskiego ciała zaburzającego
constexpr double kPassFraction = 0.02;    // czasu przelotu d/v obok ciała, którego przyciąganie się liczy
constexpr double kRelevant = 1e-4;        // ciało "się liczy", gdy przyciąga z siłą > 1e-4 głównego przyciągania

// Położenia i prędkości wszystkich ciał względem `ref` w chwili t oraz przyspieszenie samego `ref`. Liczone raz na
// chwilę - w kroku RK4 te same chwile powtarzają się kilka razy.
struct FrameBodies {
    int count = 0;
    std::array<DVec3, kMaxBodies> r{}, v{};
    DVec3 frameAccel{};   // przyspieszenie ciała odniesienia (wyraz pośredni)
};

// Stany wszystkich ciał w chwili t - z pamięci podręcznej wątku. Te same chwile wracają: enckeStepSize i początek kroku to ta sama
// chwila, koniec kroku to początek następnego, a lot przez strefy pyta o tę samą chwilę w różnych układach. Pamięć jest osobna
// dla każdego wątku (planowanie w tle) i rozróżnia efemerydy po numerze (kopie SolarSystem mają wspólną - ten sam numer).
const std::array<OrbitState, kMaxBodies>& bodyStates(const SolarSystem& system, double t) {
    struct Entry {
        unsigned long long id = 0;
        double t = 0.0;
        std::array<OrbitState, kMaxBodies> s{};
    };
    thread_local std::array<Entry, 4> cache;
    thread_local size_t next = 0;
    const unsigned long long id = system.ephemerisId();
    for (const Entry& e : cache) {
        if (e.id == id && e.t == t) return e.s;
    }
    if (system.count() > kMaxBodies) throw std::logic_error("gravity: za dużo ciał (kMaxBodies)");
    Entry& e = cache[next];
    next = (next + 1) % cache.size();
    e.id = id;
    e.t = t;
    system.absoluteStates(t, e.s.data());
    return e.s;
}

// Położenia i prędkości wszystkich ciał względem ciała odniesienia w chwili t oraz przyspieszenie samego ciała
// odniesienia (frameAccel) - potrzebne, bo nasz układ odniesienia też jest przyciągany przez inne ciała.
FrameBodies frameBodies(const SolarSystem& system, int ref, double t) {
    FrameBodies f;
    f.count = std::min(system.count(), kMaxBodies);
    const std::array<OrbitState, kMaxBodies>& abs = bodyStates(system, t);
    const OrbitState& origin = abs[static_cast<size_t>(ref)];
    for (int k = 0; k < f.count; ++k) {
        f.r[static_cast<size_t>(k)] = abs[static_cast<size_t>(k)].r - origin.r;
        f.v[static_cast<size_t>(k)] = abs[static_cast<size_t>(k)].v - origin.v;
    }
    // Wyraz pośredni: przyciąganie wszystkich pozostałych ciał w środku ciała odniesienia - jego własne przyspieszenie. Ciała
    // naprawdę poruszają się pod wpływem tych sił (efemeryda, ephemeris.h), więc statek w każdym układzie leci tak samo, a na
    // granicy strefy przyspieszenie się nie zmienia. Dotyczy też gwiazdy: ona też się chwieje (najmocniej ciągnie ją Grom).
    for (int k = 0; k < f.count; ++k) {
        if (k == ref) continue;
        const DVec3& rk = f.r[static_cast<size_t>(k)];
        const double d2 = lengthSq(rk);
        f.frameAccel += rk * (system.body(k).mu / (d2 * std::sqrt(d2)));
    }
    return f;
}

// Zaburzenie ruchu statku w punkcie r: przyciąganie wszystkich innych ciał (a = mu d / |d|^3) minus przyciąganie,
// jakie czuje samo ciało odniesienia. Zostaje różnica - "siła pływowa"; daleko od innych ciał prawie zero.
DVec3 perturbation(const SolarSystem& system, int ref, const FrameBodies& f, const DVec3& r) {
    DVec3 a = -f.frameAccel;
    for (int k = 0; k < f.count; ++k) {
        if (k == ref) continue;
        const DVec3 d = f.r[static_cast<size_t>(k)] - r;
        const double d2 = lengthSq(d);
        a += d * (system.body(k).mu / (d2 * std::sqrt(d2)));
    }
    return a;
}

} // namespace

DVec3 perturbingAcceleration(const SolarSystem& system, int ref, const DVec3& r, double t) {
    return perturbation(system, ref, frameBodies(system, ref, t), r);
}

DVec3 gravityAcceleration(const SolarSystem& system, int ref, const DVec3& r, double t) {
    const DVec3 main = r * (-system.body(ref).mu / (lengthSq(r) * length(r)));
    return main + perturbingAcceleration(system, ref, r, t);
}

double enckeStepSize(const SolarSystem& system, int ref, const OrbitState& s, double t) {
    const double mu = system.body(ref).mu, r = length(s.r);
    double h = kOrbitFraction * std::sqrt(r * r * r / mu);
    const double mainAccel = mu / (r * r);
    const FrameBodies f = frameBodies(system, ref, t);
    for (int k = 0; k < f.count; ++k) {
        if (k == ref) continue;
        const double muK = system.body(k).mu;
        const double d = std::max(1.0, length(f.r[static_cast<size_t>(k)] - s.r));
        if (muK / (d * d) < kRelevant * mainAccel) continue;   // za słabe, żeby ograniczać krok
        h = std::min(h, kNearFraction * std::sqrt(d * d * d / muK));
        const double vRel = length(s.v - f.v[static_cast<size_t>(k)]);
        if (vRel > 1e-6) h = std::min(h, kPassFraction * d / vRel);
    }
    return std::clamp(h, 1e-3, 2.0e4);
}

// Równanie Encke'a: odchyłka d = r - rho (prawdziwy tor minus stożkowa) przyspiesza o
//     a = -(mu / |rho|^3) * (d + f(q) * r) + zaburzenie(r),
// gdzie f(q) = 1 - (|rho|/|r|)^3 policzone tak, żeby nie odejmować dwóch prawie równych liczb (Battin):
//     q = d.(d - 2r) / |r|^2,   f(q) = q (3 + 3q + q^2) / (1 + (1 + q)^(3/2)).
// Wprost: mu*rho/|rho|^3 - mu*r/|r|^3 to różnica dwóch wektorów długości ~7 m/s^2 różniących się o 1e-9 - zostałoby
// kilka cyfr znaczących. Ze wzoru Battina wynik ma pełną dokładność.
OrbitState enckeStep(const SolarSystem& system, int ref, const OrbitState& s, double t, double h) {
    const double mu = system.body(ref).mu;
    const OrbitState rhoMid = propagate(s, mu, 0.5 * h), rhoEnd = propagate(s, mu, h);
    const FrameBodies f0 = frameBodies(system, ref, t), fMid = frameBodies(system, ref, t + 0.5 * h),
                      fEnd = frameBodies(system, ref, t + h);
    auto accel = [&](const OrbitState& rho, const FrameBodies& f, const DVec3& d) {
        const DVec3 r = rho.r + d;
        const double q = dot(d, d - r * 2.0) / lengthSq(r);
        const double fq = q * (3.0 + 3.0 * q + q * q) / (1.0 + std::pow(1.0 + q, 1.5));
        const double rho2 = lengthSq(rho.r);
        return (d + r * fq) * (-mu / (rho2 * std::sqrt(rho2))) + perturbation(system, ref, f, r);
    };
    // Runge-Kutta 4 dla d'' = a(t, d) od d = 0, d' = 0 (orbita odniesienia założona w tym stanie).
    const DVec3 k1v = accel(s, f0, {});
    const DVec3 k2x = k1v * (0.5 * h), k2v = accel(rhoMid, fMid, DVec3{});
    const DVec3 k3x = k2v * (0.5 * h), k3v = accel(rhoMid, fMid, k2x * (0.5 * h));
    const DVec3 k4x = k3v * h, k4v = accel(rhoEnd, fEnd, k3x * h);
    // Pozycja: d = h/6 (k1x + 2 k2x + 2 k3x + k4x), gdzie k1x = 0 (odchyłka prędkości na starcie zero).
    const DVec3 d = (k2x * 2.0 + k3x * 2.0 + k4x) * (h / 6.0);
    const DVec3 dv = (k1v + k2v * 2.0 + k3v * 2.0 + k4v) * (h / 6.0);
    return {rhoEnd.r + d, rhoEnd.v + dv};
}

OrbitState propagatePerturbed(const SolarSystem& system, int ref, const OrbitState& s, double t, double dt) {
    OrbitState x = s;
    double done = 0.0;
    for (int guard = 0; done < dt && guard < 200000; ++guard) {
        const double h = std::min(enckeStepSize(system, ref, x, t + done), dt - done);
        x = enckeStep(system, ref, x, t + done, h);
        done += h;
    }
    return x;
}

OrbitState flyPerturbed(const SolarSystem& system, const OrbitState& s, int& body, double t, double tEnd) {
    OrbitState x = s;
    for (int guard = 0; t < tEnd && guard < 200000; ++guard) {
        const double h = std::min(enckeStepSize(system, body, x, t), tEnd - t);
        x = enckeStep(system, body, x, t, h);
        t += h;
        // Zmiana strefy to tylko zmiana układu odniesienia (ruch ten sam) - po kroku wystarczy.
        const CelestialBody& b = system.body(body);
        if (b.parent >= 0 && length(x.r) > b.soi) {
            x = system.convert(x, body, b.parent, t);
            body = b.parent;
            continue;
        }
        for (int c = 0; c < system.count(); ++c) {
            if (system.body(c).parent != body || length(x.r - system.relativeState(c, t).r) >= system.body(c).soi * 0.9999) continue;
            x = system.convert(x, body, c, t);
            body = c;
            break;
        }
    }
    return x;
}

} // namespace space
