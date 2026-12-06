// Siły na statek: ciąg, opór powietrza, spadochron; stabilizacja i sterowanie obrotem.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "sim/flight_sim.h"

namespace space {

using namespace engine3d::physics;

namespace {
constexpr double kAxialDrag = 0.35, kTailFactor = 2.2;   // opór czołowy; tyłem (płaskie dno) większy
} // namespace

// Efektywna powierzchnia oporu lądownika lecącego dnem do przodu: Cd * S, gdzie S = pi r^2 (przekrój), a Cd
// to opór czołowy razy współczynnik "tyłem" (płaskie dno hamuje mocniej niż dziób).
double FlightSim::landerDragArea() {
    const double r = stageDefs()[kLanderStage].radius;
    return kAxialDrag * kTailFactor * kPi * r * r;
}

// Czy na tym ciele sam spadochron wystarczy do lądowania. Prędkość graniczna pod czaszą: ciężar = opór
// => m g = 1/2 rho v^2 CdS => v = sqrt(2 m g / (rho CdS)); poniżej 8 m/s przyziemienie jest bezpieczne.
bool FlightSim::chuteLands(int body) const {
    const CelestialBody& b = system_.body(body);
    if (b.atmosphere.height <= 0.0) return false;
    const StageDef& d = stageDefs()[kLanderStage];
    const double weight = (d.dryMass + d.fuelMass) * b.surfaceGravity();
    return std::sqrt(2.0 * weight / (b.density(0.0) * kChuteDragArea)) < 8.0;   // prędkość opadania pod czaszą
}

// --- Kierunki stabilizacji ---

bool FlightSim::desiredDirection(DVec3& dir) const {
    if (controls.useDirection) {
        dir = normalize(controls.direction);
        return true;
    }
    const OrbitState s = state();
    // Nisko nad powierzchnią "prograd" to kierunek względem ziemi, a ona się nie rusza - ten sam wektor prędkości.
    const OrbitFrame f = orbitFrame(s);
    if (parkedHere()) {   // kierunki względem czekającego stopnia
        const OrbitState p = parkedState();
        if (controls.sas == SasMode::Dock) {
            dir = toDouble(engine3d::rotateVector(parkedOrientation(), {0.0f, 1.0f, 0.0f}));
            return true;
        }
        if (controls.relative) {
            const DVec3 rel = s.v - p.v;
            if (controls.sas == SasMode::Prograde || controls.sas == SasMode::Retrograde) {
                dir = normalize(rel) * (controls.sas == SasMode::Prograde ? 1.0 : -1.0);
                return length(rel) > 0.1;
            }
            if (controls.sas == SasMode::Target) {
                dir = normalize(p.r - s.r);
                return true;
            }
        }
    }
    switch (controls.sas) {
    case SasMode::Prograde: dir = f.prograde; return lengthSq(s.v) > 1.0;
    case SasMode::Retrograde: dir = -f.prograde; return lengthSq(s.v) > 1.0;
    case SasMode::Normal: dir = f.normal; return true;
    case SasMode::AntiNormal: dir = -f.normal; return true;
    case SasMode::RadialOut: dir = f.radial; return true;
    case SasMode::RadialIn: dir = -f.radial; return true;
    case SasMode::SurfaceUp: dir = normalize(s.r); return true;
    case SasMode::Maneuver: {
        const DVec3 dv = nodeRemaining();
        dir = normalize(dv);
        return lengthSq(dv) > 1e-6;
    }
    case SasMode::Target: {
        const OrbitState t = system_.absoluteState(targetBody, time_), me = system_.absoluteState(refBody_, time_);
        dir = normalize(t.r - me.r - s.r);
        return true;
    }
    default: return false;
    }
}

// Regulator obrotu: błąd kąta -> żądana prędkość kątowa (taka, z której zdążymy wyhamować) -> moment siły.
void FlightSim::applyAttitude() {
    RigidBody& b = physics_.body(ship_);
    const StageDef& d = vessel_.def(vessel_.activeStage());
    const double thrustPart = thrust_ / std::max(1.0, d.thrustVac);
    const double torquePitch = d.rcsTorque + d.gimbalTorque * thrustPart;
    const double torqueRoll = d.rcsTorque * 0.4 + d.gimbalTorque * 0.05 * thrustPart;
    if (b.invInertiaLocal.x <= 0.0f) return;
    const double ix = 1.0 / b.invInertiaLocal.x, iy = 1.0 / b.invInertiaLocal.y, iz = 1.0 / b.invInertiaLocal.z;
    const Quaternion inv = engine3d::conjugate(b.orientation);
    const Vec3 wLocal = engine3d::rotateVector(inv, b.angularVelocity);
    const Vec3 in = controls.rotation;
    const bool manual = std::abs(in.x) + std::abs(in.y) + std::abs(in.z) > 0.01f;

    const double alpha = torquePitch / std::max(ix, iz);   // największe przyspieszenie kątowe
    auto rateFor = [&](double angle) {
        const double mag = std::abs(angle);
        const double rate = std::min({0.6, std::sqrt(2.0 * alpha * mag) * 0.65, mag * 2.0});
        return std::copysign(rate, angle);
    };
    DVec3 want{};   // żądana prędkość kątowa w układzie statku
    DVec3 dir;
    bool active = true;
    if (manual) {
        const double maxRate = std::clamp(alpha * 3.0, 0.08, 0.55);
        want = {in.x * maxRate, in.y * 0.6, in.z * maxRate};
        holdValid_ = false;
    } else if (desiredDirection(dir)) {
        // Oś obrotu prostopadła do dziobu i celu; dziób to lokalne +Y.
        const Vec3 local = engine3d::rotateVector(inv, toFloat(dir));
        const double angle = std::acos(std::clamp(static_cast<double>(local.y), -1.0, 1.0));
        // Cel dokładnie z tyłu: oś obrotu nieokreślona, wybieramy X.
        const Vec3 axis = angle > 3.1 ? Vec3{1.0f, 0.0f, 0.0f} : engine3d::normalize(Vec3{local.z, 0.0f, -local.x});
        const double rate = rateFor(angle);
        want = {axis.x * rate, 0.0, axis.z * rate};
        holdValid_ = false;
    } else if (controls.sas != SasMode::Off) {
        // Utrzymanie położenia z chwili puszczenia sterów (po wyhamowaniu obrotu).
        if (!holdValid_) {
            if (length(b.angularVelocity) < 0.03f) {
                holdAttitude_ = b.orientation;
                holdValid_ = true;
            }
        } else {
            Quaternion err = engine3d::multiply(inv, holdAttitude_);
            if (err.w < 0.0f) err = {-err.x, -err.y, -err.z, -err.w};
            want = {rateFor(2.0 * err.x), rateFor(2.0 * err.y), rateFor(2.0 * err.z)};
        }
    } else {
        active = false;
    }
    if (!active) return;
    constexpr double tau = 0.12;   // w takim czasie chcemy osiągnąć żądaną prędkość kątową
    const Vec3 torque{
        static_cast<float>(std::clamp((want.x - wLocal.x) * ix / tau, -torquePitch, torquePitch)),
        static_cast<float>(std::clamp((want.y - wLocal.y) * iy / tau, -torqueRoll, torqueRoll)),
        static_cast<float>(std::clamp((want.z - wLocal.z) * iz / tau, -torquePitch, torquePitch))};
    physics_.applyTorque(ship_, engine3d::rotateVector(b.orientation, torque));
}

// --- Przewidywanie hamowania ---

BrakePrediction FlightSim::predictBrake(bool landerOnly, double thrustFactor, bool drag, double dropHeight) const {
    Vessel v = vessel_;
    while (landerOnly && v.activeStage() < kLanderStage) v.dropStage();
    return predictBrakeFrom(state(), v, thrustFactor, drag, dropHeight);
}

double FlightSim::baseDistance() const { return baseDistance(up()); }

// Odległość od bazy po powierzchni (długość łuku): kąt między kierunkami (acos iloczynu skalarnego) razy promień.
double FlightSim::baseDistance(const DVec3& dir) const {
    const PlanetTerrain& terr = terrain(refBody_);
    if (!terr.hasBase()) return 1e30;
    return std::acos(std::clamp(dot(normalize(dir), terr.baseDir()), -1.0, 1.0)) * ref().radius;
}

// Prognoza hamowania silnikiem: symuluje opadanie krokami 0,25 s (grawitacja, ciąg wstecz, opcjonalnie opór
// i odrzucenie stopnia) aż do zatrzymania albo uderzenia w grunt. Wynik: czy się zatrzyma, na jakiej wysokości, z jaką prędkością uderzy.
BrakePrediction FlightSim::predictBrakeFrom(OrbitState s, Vessel v, double thrustFactor, bool drag, double dropHeight) const {
    BrakePrediction out;
    const CelestialBody& b = ref();
    const PlanetTerrain& terr = terrain(refBody_);
    const double dt = 0.25;
    for (int i = 0; i < 2400; ++i) {
        const double speed = length(s.v), r = length(s.r);
        const DVec3 up = s.r / r;
        const double ground = r - b.radius - terr.height(up);
        out.stopDir = up;
        if (speed < 6.0 || (dot(s.v, up) > 0.0 && speed < 40.0)) {
            out.stops = true;
            out.height = ground;
            return out;
        }
        if (ground < 0.0) {
            out.impactSpeed = speed;
            out.height = ground;
            return out;
        }
        while (ground < dropHeight && v.dropStage()) {}
        // Wypalony stopień odpada (prawdziwe odrzucenie trwa chwilę - tu od razu).
        if (v.fuel(v.activeStage()) <= 0.0 && !v.dropStage()) {
            out.impactSpeed = speed;
            out.height = -1.0;
            return out;
        }
        const double alt = r - b.radius, p = b.pressure(alt);
        const double thrust = v.availableThrust(p) * thrustFactor;
        DVec3 a = s.v * (-thrust / (v.mass() * speed)) - up * (b.mu / (r * r));
        if (drag && b.atmosphere.height > 0.0) {
            const double rad = v.def(v.activeStage()).radius;
            a += s.v * (-0.5 * b.density(alt) * speed * landerDragArea() * (rad * rad) / (1.35 * 1.35) / v.mass());
        }
        v.burn(thrust, p, dt);
        s.v += a * dt;
        s.r += s.v * dt;
        out.time += dt;
    }
    return out;
}

// --- Siły ---

void FlightSim::applyForces(double dt) {
    const double p = pressure();
    vessel_.throttle = std::clamp(controls.throttle, 0.0, 1.0);
    thrust_ = 0.0;
    if (vessel_.throttle > 0.0) {
        thrust_ = vessel_.burn(vessel_.availableThrust(p) * vessel_.throttle, p, dt);
        if (thrust_ > 0.0) {
            const double accel = thrust_ / vessel_.mass();
            const DVec3 f = forward();
            physics_.applyForce(ship_, toFloat(f * thrust_));
            // Wykonywanie manewru: od zapamiętanej zmiany prędkości odejmujemy to, co już dał silnik.
            if (!nodes.empty()) {
                if (!nodeLocked_ && time_ > nodeBurnStart() - 60.0) {
                    nodeRemaining_ = nodeRemaining();
                    nodeLocked_ = true;
                }
                if (nodeLocked_) nodeRemaining_ -= f * (accel * dt);
            }
        }
    }
    // Silniczki manewrowe: przesuwanie bez obracania (cumowanie, drobne poprawki). Tylko w locie.
    const float push = length(controls.translation);
    if (push > 0.01f && mode_ == MotionMode::FreeFall && vessel_.useFuel(kRcsForce / (220.0 * kG0) * std::min(1.0f, push) * dt)) {
        const Vec3 local = controls.translation * (1.0f / std::max(1.0f, push));
        const Vec3 f = engine3d::rotateVector(physics_.body(ship_).orientation, local) * static_cast<float>(kRcsForce);
        physics_.applyForce(ship_, f);
        if (!nodes.empty() && nodeLocked_) nodeRemaining_ -= toDouble(f) * (dt / vessel_.mass());
    }
    updateMass();
    applyAerodynamics(dt);
}

// Po zużyciu paliwa albo odrzuceniu stopnia: nowa masa i tensor bezwładności ciała fizyki (bezwładność na
// jednostkę masy kształtu razy masa) - lżejsza rakieta szybciej przyspiesza i obraca się.
void FlightSim::updateMass() {
    RigidBody& b = physics_.body(ship_);
    const double m = vessel_.mass();
    b.invMass = static_cast<float>(1.0 / m);
    b.invInertiaLocal = {static_cast<float>(1.0 / (m * inertiaPerMass_.x)), static_cast<float>(1.0 / (m * inertiaPerMass_.y)),
                         static_cast<float>(1.0 / (m * inertiaPerMass_.z))};
}

// Opór: wzdłuż kadłuba mały, w poprzek duży. Siła poprzeczna zaczepiona za środkiem masy (stateczniki pierwszego
// stopnia) ustawia rakietę dziobem w kierunku lotu jak chorągiewkę.
void FlightSim::applyAerodynamics(double dt) {
    const double rho = ref().density(altitude());
    const DVec3 v = state().v;   // planety się nie obracają, więc powietrze stoi
    const double speed = length(v);
    dynamicPressure_ = 0.5 * rho * speed * speed;
    const int a = vessel_.activeStage();
    double len = 0.0, rad = 0.0;
    for (int i = a; i < kStageCount; ++i) {
        len += vessel_.def(i).length;
        rad = std::max(rad, vessel_.def(i).radius);
    }
    const DVec3 f = forward();
    const DVec3 vDir = speed > 0.5 ? v / speed : f;
    const double cosA = dot(f, vDir);
    updateHeating(rho, speed, rad, cosA, dt);   // także w próżni - poszycie stygnie
    if (rho <= 0.0 || speed < 0.5 || !physics_.valid(ship_)) return;
    const RigidBody& b = physics_.body(ship_);
    const DVec3 lateral = rejectFrom(vDir, f);
    const double axialArea = kAxialDrag * kPi * rad * rad * (cosA > 0.0 ? 1.0 : kTailFactor);
    const double sideArea = 0.9 * len * rad * 2.0;
    // Siły ograniczone tak, żeby w jednym kroku nie odwróciły prędkości (mała masa w gęstym powietrzu).
    const double m = vessel_.mass();
    const double maxF = m * speed / (kFixed * 4.0);
    const DVec3 axial = f * (-std::copysign(std::min(dynamicPressure_ * axialArea * cosA * cosA, maxF), cosA));
    const DVec3 side = lateral * (-std::min(dynamicPressure_ * sideArea * 0.6, maxF));
    physics_.applyForce(ship_, toFloat(axial));
    const double arm = a == 0 ? 0.10 * len : 0.02 * len;
    physics_.applyForceAt(ship_, toFloat(side), b.position + toFloat(f * -arm));
    // Tłumienie obrotu w powietrzu.
    const Vec3 damp = b.angularVelocity * static_cast<float>(-dynamicPressure_ * 0.02 * sideArea * len * len / std::max(50.0, speed));
    physics_.applyTorque(ship_, damp);
    if (vessel_.chuteDeployed) {
        // Otwiera się stopniowo (refowanie): szarpnięcie najwyżej ok. 6 g, potem pełna czasza.
        const double drag = std::min({dynamicPressure_ * kChuteDragArea, maxF * 0.6, m * 60.0});
        physics_.applyForceAt(ship_, toFloat(vDir * -drag), b.position + toFloat(f * (len * 0.5)));
        if (dynamicPressure_ > 9000.0) {
            vessel_.chuteDeployed = false;
            event(FlightEventType::Warning, "Spadochron zerwany - za duża prędkość!");
        }
    }
}

// Nagrzewanie: dno (osłona ablacyjna) i dziób grzeją się osobno (heating.h). Przy 80% granicy ostrzeżenie, po wyczerpaniu
// osłony komunikat, powyżej granicy statek się rozpada (jak rozbicie - odłamki).
void FlightSim::updateHeating(double density, double speed, double hullRadius, double cosAngle, double dt) {
    const double shieldBefore = heat_.shield;
    heat_ = stepHeat(heat_, density, speed, hullRadius, cosAngle, dt);
    const double frac = heatFraction(heat_);
    char text[128];
    if (frac >= 1.0) {
        std::snprintf(text, sizeof(text), "Spłonął w atmosferze: poszycie %.0f K (%s)", heat_.hottest(),
                      heat_.nose > heat_.bottom ? "lot dziobem - bez osłony" : "osłona wyczerpana");
        destroyShip(text);
        return;
    }
    if (frac > heat::kWarnFraction && !heatWarned_) {
        heatWarned_ = true;
        std::snprintf(text, sizeof(text), "Przegrzanie poszycia: %.0f K - obróć dnem do przodu, zwolnij!", heat_.hottest());
        event(FlightEventType::Warning, text);
    } else if (frac < heat::kWarnFraction - 0.15) {
        heatWarned_ = false;
    }
    if (shieldBefore > 0.25 && heat_.shield <= 0.25 && !shieldWarned_) {
        shieldWarned_ = true;
        event(FlightEventType::Warning, "Osłona termiczna prawie wyczerpana (25%)");
    }
}

} // namespace space
