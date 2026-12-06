// Stopnie rakiety: masy, ciąg, zużycie paliwa, wzór Ciołkowskiego.
#include "sim/vessel.h"

#include <algorithm>
#include <cmath>

namespace space {

const std::vector<StageDef>& stageDefs() {
    static const std::vector<StageDef> defs = {
        // nazwa              sucha   paliwo   ciąg      Isp próż. morze  gimbal    rcs     dł.   promień
        {"Stopień 1",         2600.0, 19000.0, 560000.0, 305.0, 280.0, 900000.0,  60000.0, 14.0, 1.7},
        {"Stopień 2",         1100.0, 6200.0,  120000.0, 345.0, 190.0, 160000.0,  9000.0,  7.5,  1.5},
        {"Lądownik",          1500.0, 2300.0,  46000.0,  330.0, 220.0, 22000.0,   6000.0,  5.2,  1.35},
    };
    return defs;
}

Vessel::Vessel() {
    for (const StageDef& d : stageDefs()) fuel_.push_back(d.fuelMass);
}

double Vessel::mass() const {
    double m = 0.0;
    for (int i = active_; i < kStageCount; ++i) m += def(i).dryMass + fuel(i);
    return m;
}

// Impuls właściwy aktywnego silnika przy ciśnieniu (w atmosferach): liniowo od próżni (p = 0) do poziomu morza (p = 1) -
// w powietrzu dysza pracuje gorzej.
double Vessel::isp(double pressure) const {
    const StageDef& d = def(active_);
    return d.ispVac + (d.ispSea - d.ispVac) * std::clamp(pressure, 0.0, 1.0);
}

// Ciąg maksymalny przy ciśnieniu: ciąg = przepływ masy * Isp * g0, a przepływ jest stały - więc ciąg skaluje się jak Isp.
double Vessel::maxThrust(double pressure) const {
    // Przepływ paliwa jest stały, więc ciąg maleje razem z Isp.
    return def(active_).thrustVac * isp(pressure) / def(active_).ispVac;
}

double Vessel::stageDeltaV(int i, double pressure) const {
    double above = 0.0;
    for (int k = i + 1; k < kStageCount; ++k) above += def(k).dryMass + fuel(k);
    const double dry = above + def(i).dryMass;
    const double isp = def(i).ispVac + (def(i).ispSea - def(i).ispVac) * std::clamp(pressure, 0.0, 1.0);
    return isp * kG0 * std::log((dry + fuel(i)) / dry);
}

double Vessel::totalDeltaV() const {
    double dv = 0.0;
    for (int i = active_; i < kStageCount; ++i) dv += stageDeltaV(i, 0.0);
    return dv;
}

double Vessel::burn(double thrust, double pressure, double dt) {
    double& f = fuel_[static_cast<size_t>(active_)];
    if (f <= 0.0 || thrust <= 0.0) return 0.0;
    const double need = thrust / (isp(pressure) * kG0) * dt;
    if (need <= f) {
        f -= need;
        return thrust;
    }
    const double k = f / need;
    f = 0.0;
    return thrust * k;
}

double Vessel::burnTime(double dv, double pressure) const {
    Vessel v = *this;
    double t = 0.0;
    while (dv > 0.0) {
        const double stageDv = v.stageDeltaV(v.active_, pressure);
        const double m0 = v.mass(), ve = v.isp(pressure) * kG0, flow = v.maxThrust(pressure) / ve;
        const double use = std::min(dv, stageDv);
        t += m0 * (1.0 - std::exp(-use / ve)) / flow;
        dv -= use;
        if (dv <= 0.0 || !v.dropStage()) break;
    }
    return t;
}

bool Vessel::useFuel(double kg) {
    double& f = fuel_[static_cast<size_t>(active_)];
    if (f <= 0.0) return false;
    f = std::max(0.0, f - kg);
    return true;
}

bool Vessel::dropStage() {
    if (active_ >= kStageCount - 1) return false;
    fuel_[static_cast<size_t>(active_)] = 0.0;
    ++active_;
    return true;
}

double Vessel::stageBase(int i) const {
    double y = 0.0;
    for (int k = 0; k < i; ++k) y += def(k).length;
    return y;
}

double Vessel::totalLength() const { return stageBase(kStageCount); }

} // namespace space
