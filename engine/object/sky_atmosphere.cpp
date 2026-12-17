// Model atmosfery na CPU - kopia rachunku z engine/shaders/shared/sky/atmosphere_scatter.slang (opis tam).
#include "object/sky_atmosphere.h"

#include <algorithm>
#include <cmath>

namespace engine3d {

namespace {
struct D3 {
    double x, y, z;
};
D3 operator*(const D3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
D3 operator-(const D3& a, const D3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double dot(const D3& a, const D3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double length(const D3& a) { return std::sqrt(dot(a, a)); }

// Funkcja Chapmana: ile razy dłuższa jest droga promienia przez atmosferę wykładniczą pod kątem (mu = cos kąta od
// pionu) niż pionowo. x = promień planety / wysokość skali. Przybliżenie analityczne, dla promienia w dół (mu < 0)
// z odbiciem względem najniższego punktu promienia. Z niej liczy się zaczerwienienie słońca przy horyzoncie.
double chapman(double x, double mu) {
    const double c = std::sqrt(1.5707963 * x);
    if (mu >= 0.0) return c / ((c - 1.0) * mu + 1.0);
    const double s = std::sqrt(std::max(0.0, 1.0 - mu * mu));
    const double x0 = x * s;
    const double c0 = std::sqrt(1.5707963 * x0);
    return 2.0 * c0 * std::exp(std::min(60.0, x - x0)) - c / ((c - 1.0) * -mu + 1.0);
}

// Wejście i wyjście promienia z kuli o środku center (względem kamery).
bool sphereHit(const D3& center, double radius, const D3& dir, double& t0, double& t1) {
    const double tca = dot(center, dir);
    const D3 perp = center - dir * tca;
    const double d2 = dot(perp, perp);
    t0 = t1 = 0.0;
    if (d2 > radius * radius) return false;
    const double thc = std::sqrt(radius * radius - d2);
    t0 = tca - thc;
    t1 = tca + thc;
    return t1 > 0.0;
}
} // namespace

Vec3 skySunTransmittance(const SkyAtmosphere& air, float altitude, float sinElevation) {
    const double h = std::max(0.0f, altitude);
    const double r = air.radius + h;
    const double rho = std::exp(-h / air.scaleHeight);
    const double depth = rho * air.scaleHeight * chapman(r / air.scaleHeight, sinElevation);
    const double m = air.mie * 1.1;
    return {static_cast<float>(std::exp(-(air.rayleigh.x + m) * depth)), static_cast<float>(std::exp(-(air.rayleigh.y + m) * depth)),
            static_cast<float>(std::exp(-(air.rayleigh.z + m) * depth))};
}

Vec3 skyRadiance(const SkyAtmosphere& air, const Vec3& dirIn, const Vec3& sunIn, float altitude, int steps) {
    const Vec3 dn = normalize(dirIn), sn = normalize(sunIn);
    const D3 dir{dn.x, dn.y, dn.z}, sun{sn.x, sn.y, sn.z};
    const D3 center{0.0, -(air.radius + std::max(0.0f, altitude)), 0.0};
    double t0, t1;
    if (!sphereHit(center, air.radius + air.height, dir, t0, t1)) return {};
    t0 = std::max(t0, 0.0);
    double g0, g1;   // promień w dół trafia w ziemię - dalej nie liczymy
    if (sphereHit(center, air.radius, dir, g0, g1) && g0 > 0.0) t1 = std::min(t1, g0);
    if (t1 <= t0) return {};
    const double cosS = dot(dir, sun);
    const double phaseR = 0.0596831 * (1.0 + cosS * cosS);
    const double g2 = air.mieG * air.mieG;
    const double phaseM = 0.0795775 * (1.0 - g2) / std::pow(std::max(1e-4, 1.0 + g2 - 2.0 * air.mieG * cosS), 1.5);
    const double br[3] = {air.rayleigh.x, air.rayleigh.y, air.rayleigh.z}, m = air.mie;
    double sum[3] = {0.0, 0.0, 0.0}, depthView = 0.0, prev = t0;
    for (int i = 0; i < steps; ++i) {
        const double u1 = (i + 1.0) / steps, w = u1 * u1;   // kamera w atmosferze: próbki gęściej przy niej
        const double next = t0 + (t1 - t0) * w, dt = next - prev, t = prev + dt * 0.5;
        prev = next;
        const D3 p = dir * t - center;
        const double r = length(p), h = std::max(0.0, r - air.radius);
        const double rho = std::exp(-h / air.scaleHeight);
        depthView += rho * dt;
        const double depthSun = rho * air.scaleHeight * chapman(r / air.scaleHeight, dot(p, sun) / r);
        for (int c = 0; c < 3; ++c) sum[c] += std::exp(-(br[c] + m * 1.1) * (depthView + depthSun)) * rho * dt;
    }
    float out[3];
    for (int c = 0; c < 3; ++c) {
        const double L = air.sunIntensity * sum[c] * (br[c] * phaseR + m * phaseM);
        out[c] = static_cast<float>(1.0 - std::exp(-L * air.exposure));
    }
    return {out[0], out[1], out[2]};
}

} // namespace engine3d
