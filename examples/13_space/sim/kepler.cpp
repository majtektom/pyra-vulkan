// Ruch keplerowski: zmienne uniwersalne, elementy orbity, zagadnienie Lamberta.
#include "sim/kepler.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace space {

namespace {
// Funkcje Stumpffa: wspólny zapis sinusa/kosinusa (elipsa, z > 0) i ich odpowiedników hiperbolicznych (z < 0).
// Przy z bliskim 0 (prawie parabola) - szereg, bo wzory dzielą 0 przez 0.
void stumpff(double z, double& C, double& S) {
    if (z > 1e-6) {
        const double sz = std::sqrt(z);
        C = (1.0 - std::cos(sz)) / z;
        S = (sz - std::sin(sz)) / (sz * z);
    } else if (z < -1e-6) {
        const double sz = std::sqrt(-z);
        C = (std::cosh(sz) - 1.0) / -z;
        S = (std::sinh(sz) - sz) / (sz * -z);
    } else {
        C = 0.5 - z / 24.0 + z * z / 720.0;
        S = 1.0 / 6.0 - z / 120.0 + z * z / 5040.0;
    }
}
} // namespace

// Elementy orbity ze stanu (położenie, prędkość). Moment pędu h = r x v (prostopadły do płaszczyzny orbity),
// energia = v^2/2 - mu/r (ujemna = orbita zamknięta), wektor mimośrodu e = (v x h)/mu - r/|r| wskazuje perycentrum,
// półoś a = -mu/(2 energia), parametr p = h^2/mu, perycentrum p/(1+e), apocentrum a(1+e); nachylenie z kierunku h.
OrbitElements computeElements(const OrbitState& s, double mu) {
    OrbitElements el;
    el.mu = mu;
    const double r = length(s.r), v2 = lengthSq(s.v);
    el.h = cross(s.r, s.v);
    const double h = length(el.h);
    el.energy = 0.5 * v2 - mu / r;
    const DVec3 eVec = cross(s.v, el.h) / mu - s.r / r;
    el.e = length(eVec);
    el.p = h * h / mu;
    el.a = std::abs(el.energy) > 1e-12 ? -mu / (2.0 * el.energy) : std::numeric_limits<double>::infinity();
    el.periapsis = el.p / (1.0 + el.e);
    // Apocentrum z a(1+e), nie z p/(1-e): przy torze prawie pionowym (statek stoi na gruncie, e -> 1) p i 1-e są bliskie zera
    // i iloraz wychodzi przypadkowy (nawet nieskończony), a a(1+e) = 2a to wtedy po prostu najwyższy punkt rzutu w górę.
    el.apoapsis = el.energy < 0.0 ? el.a * (1.0 + el.e) : std::numeric_limits<double>::infinity();
    const DVec3 n = h > 0.0 ? el.h / h : DVec3{0.0, 1.0, 0.0};
    el.inclination = std::acos(std::clamp(n.y, -1.0, 1.0));
    const DVec3 node = cross(DVec3{0.0, 1.0, 0.0}, n);   // linia węzłów: przecięcie płaszczyzny orbity z równikiem
    el.ascendingNode = length(node) > 1e-6 ? normalize(node) : DVec3{};
    // Prawie okrąg nie ma wyraźnego perycentrum - bierzemy kierunek na statek.
    el.eDir = el.e > 1e-9 ? eVec / el.e : s.r / r;
    el.eDir = normalize(rejectFrom(el.eDir, n));
    el.qDir = cross(n, el.eDir);
    el.trueAnomaly = std::atan2(dot(s.r, el.qDir), dot(s.r, el.eDir));
    if (el.e < 1.0) {
        el.meanMotion = std::sqrt(mu / (el.a * el.a * el.a));
        el.period = 2.0 * kPi / el.meanMotion;
        const double t = timeFromPeriapsis(el, el.trueAnomaly);
        el.timeToPeriapsis = t <= 0.0 ? -t : el.period - t;
        el.timeToApoapsis = t <= el.period * 0.5 ? el.period * 0.5 - t : el.period * 1.5 - t;
    } else {
        el.meanMotion = std::sqrt(mu / std::abs(el.a * el.a * el.a));
        el.period = std::numeric_limits<double>::infinity();
        el.timeToPeriapsis = -timeFromPeriapsis(el, el.trueAnomaly);
        el.timeToApoapsis = std::numeric_limits<double>::infinity();
    }
    return el;
}

double timeFromPeriapsis(const OrbitElements& el, double nu) {
    if (el.e < 1.0) {
        const double E = 2.0 * std::atan2(std::sqrt(1.0 - el.e) * std::sin(nu * 0.5), std::sqrt(1.0 + el.e) * std::cos(nu * 0.5));
        return (E - el.e * std::sin(E)) / el.meanMotion;
    }
    // Hiperbola: anomalia hiperboliczna F; arg. atanh musi być < 1 (poza asymptotą orbita nie istnieje).
    const double k = std::sqrt((el.e - 1.0) / (el.e + 1.0)) * std::tan(nu * 0.5);
    const double F = 2.0 * std::atanh(std::clamp(k, -0.999999999, 0.999999999));
    return (el.e * std::sinh(F) - F) / el.meanMotion;
}

OrbitState stateAtTrueAnomaly(const OrbitElements& el, double nu) {
    const double r = el.p / (1.0 + el.e * std::cos(nu));
    const double vf = std::sqrt(el.mu / el.p);
    OrbitState s;
    s.r = (el.eDir * std::cos(nu) + el.qDir * std::sin(nu)) * r;
    s.v = el.eDir * (-vf * std::sin(nu)) + el.qDir * (vf * (el.e + std::cos(nu)));
    return s;
}

double timeToRadius(const OrbitState& s, double mu, double radius, bool outgoing) {
    const OrbitElements el = computeElements(s, mu);
    if (radius < el.periapsis || radius > el.apoapsis || el.e < 1e-9) return -1.0;
    const double nu = std::acos(std::clamp((el.p / radius - 1.0) / el.e, -1.0, 1.0)) * (outgoing ? 1.0 : -1.0);
    double dt = timeFromPeriapsis(el, nu) - timeFromPeriapsis(el, el.trueAnomaly);
    if (el.closed()) {
        dt = std::fmod(dt, el.period);
        if (dt < 0.0) dt += el.period;
    }
    return dt;
}

OrbitState propagate(const OrbitState& s, double mu, double dt) {
    if (dt == 0.0) return s;
    const double r0 = length(s.r);
    const double vr0 = dot(s.r, s.v) / r0;
    const double alpha = 2.0 / r0 - lengthSq(s.v) / mu;   // odwrotność półosi wielkiej
    const double sqrtMu = std::sqrt(mu);
    // Elipsa: pełne obiegi nic nie zmieniają - skracamy dt (Newton zbiega wtedy pewnie).
    if (alpha > 1e-12) {
        const double period = 2.0 * kPi / (sqrtMu * alpha * std::sqrt(alpha));
        dt = std::remainder(dt, period);
    }
    double chi = 0.0;
    if (alpha > 1e-12) {
        chi = sqrtMu * alpha * dt;
    } else if (alpha < -1e-12) {
        const double a = 1.0 / alpha;
        const double sign = dt >= 0.0 ? 1.0 : -1.0;
        const double arg = (-2.0 * mu * alpha * dt) / (dot(s.r, s.v) + sign * std::sqrt(-mu * a) * (1.0 - r0 * alpha));
        chi = arg > 0.0 ? sign * std::sqrt(-a) * std::log(arg) : sqrtMu * dt / r0;
    } else {
        chi = sqrtMu * dt / r0;
    }
    // Równanie Keplera w zmiennej uniwersalnej chi: metoda Newtona (z zabezpieczeniem Laguerre'a - zbiega zawsze).
    double C = 0.5, S = 1.0 / 6.0, z = 0.0;
    for (int i = 0; i < 60; ++i) {
        z = alpha * chi * chi;
        stumpff(z, C, S);
        const double f = r0 * vr0 / sqrtMu * chi * chi * C + (1.0 - alpha * r0) * chi * chi * chi * S + r0 * chi - sqrtMu * dt;
        const double df = r0 * vr0 / sqrtMu * chi * (1.0 - z * S) + (1.0 - alpha * r0) * chi * chi * C + r0;
        const double ddf = r0 * vr0 / sqrtMu * (1.0 - z * C) + (1.0 - alpha * r0) * chi * (1.0 - z * S);
        constexpr double n = 5.0;
        const double disc = std::sqrt(std::abs((n - 1.0) * (n - 1.0) * df * df - n * (n - 1.0) * f * ddf));
        const double step = n * f / (df + (df >= 0.0 ? disc : -disc));
        chi -= step;
        if (std::abs(step) < 1e-11 * std::max(1.0, std::abs(chi))) break;
    }
    z = alpha * chi * chi;
    stumpff(z, C, S);
    const double f = 1.0 - chi * chi / r0 * C;
    const double g = dt - chi * chi * chi / sqrtMu * S;
    OrbitState out;
    out.r = s.r * f + s.v * g;
    const double r = length(out.r);
    const double fd = sqrtMu / (r * r0) * chi * (z * S - 1.0);
    const double gd = 1.0 - chi * chi / r * C;
    out.v = s.r * fd + s.v * gd;
    return out;
}

// Metoda zmiennych uniwersalnych (Bate, Mueller, White): szukamy z, dla którego czas przelotu = tof.
// Czas rośnie z z (jednoznacznie dla < 1 obiegu), więc wystarcza bisekcja - wolniejsza od Newtona, ale pewna.
bool solveLambert(const DVec3& r1, const DVec3& r2, double tof, double mu, const DVec3& n, DVec3& v1, DVec3& v2) {
    const double m1 = length(r1), m2 = length(r2);
    const double cosd = std::clamp(dot(r1, r2) / (m1 * m2), -1.0, 1.0);
    double dtheta = std::acos(cosd);
    if (dot(cross(r1, r2), n) < 0.0) dtheta = 2.0 * kPi - dtheta;
    const double sind = std::sin(dtheta);
    if (std::abs(sind) < 1e-6 || tof <= 0.0) return false;   // dokładnie 180 st. - płaszczyzna nieokreślona
    const double A = sind * std::sqrt(m1 * m2 / (1.0 - cosd));
    const double sqrtMu = std::sqrt(mu);
    auto yOf = [&](double z, double C, double S) { return m1 + m2 + A * (z * S - 1.0) / std::sqrt(C); };
    auto timeOf = [&](double z) {
        double C, S;
        stumpff(z, C, S);
        const double y = yOf(z, C, S);
        if (y < 0.0) return -1.0;
        const double x = std::sqrt(y / C);
        return (x * x * x * S + A * std::sqrt(y)) / sqrtMu;
    };
    double lo = -400.0, hi = 4.0 * kPi * kPi - 1e-6;
    for (int i = 0; i < 200; ++i) {
        const double mid = 0.5 * (lo + hi);
        if (timeOf(mid) < tof) lo = mid;
        else hi = mid;
        if (hi - lo < 1e-12) break;
    }
    const double z = 0.5 * (lo + hi);
    double C, S;
    stumpff(z, C, S);
    const double y = yOf(z, C, S);
    if (y <= 0.0 || std::abs(timeOf(z) - tof) > 1e-3 * tof) return false;
    const double f = 1.0 - y / m1, g = A * std::sqrt(y / mu), gd = 1.0 - y / m2;
    v1 = (r2 - r1 * f) / g;
    v2 = (r2 * gd - r1) / g;
    return true;
}

// Lokalne kierunki manewrów: prograde (wzdłuż prędkości), normal (prostopadle do płaszczyzny orbity, wzdłuż r x v)
// i radial (w płaszczyźnie orbity, od planety).
OrbitFrame orbitFrame(const OrbitState& s) {
    OrbitFrame f;
    f.prograde = normalize(s.v);
    f.normal = normalize(cross(s.r, s.v));
    f.radial = cross(f.prograde, f.normal);   // od planety (dla orbity kołowej - dokładnie "w górę")
    return f;
}

} // namespace space
