// Drugi stopień czekający na orbicie: rozłączenie, lot po własnej orbicie, zbliżenie i cumowanie.
//
// Pomysł jak w lotach księżycowych: ciężki stopień z paliwem na drogę powrotną nie ląduje, tylko krąży. Lądownik schodzi,
// startuje i wraca do niego. Po zacumowaniu powstaje dokładnie ten sam zestaw co przed rozłączeniem.
#include <algorithm>
#include <cmath>

#include "physics/compound_shape.h"
#include "sim/flight_sim.h"
#include "sim/gravity.h"

namespace space {

using namespace engine3d::physics;

namespace {
constexpr double kSpawnDistance = 1800.0;    // bliżej stopień jest bryłą fizyki...
constexpr double kDespawnDistance = 2600.0;  // ...a dalej znowu tylko punktem na orbicie (różne progi - bez migotania)
constexpr double kArmDistance = 6.0;         // po rozłączeniu zaczepy uzbrajają się dopiero po odsunięciu
constexpr double kMagnetRange = 5.0;         // łagodny magnes na ostatnich metrach
constexpr double kStageReserve = 800.0;      // kg paliwa, których nie oddaje stopień 2
constexpr float kUndockSpeed = 0.25f;        // m/s - sprężyny rozdzielające
} // namespace

// Czy można zostawić stopień 2 na orbicie. Warunki: aktywny jest stopień 2, nic jeszcze nie czeka, silnik nie
// pracuje, orbita jest stała (zamknięta, ponad atmosferą i górami, z dala od granicy strefy). Powód odmowy trafia do why.
bool FlightSim::canUndock(std::string* why) const {
    auto no = [&](const char* text) {
        if (why) *why = text;
        return false;
    };
    if (destroyed_ || !physics_.valid(ship_)) return no("statek zniszczony");
    if (vessel_.activeStage() != kOrbiterStage) return no(vessel_.activeStage() < kOrbiterStage ? "najpierw odrzuć pierwszy stopień" : "lądownik leci sam");
    if (parked_.exists) return no("jeden stopień już czeka");
    if (thrust_ > 0.0 || controls.throttle > 0.0) return no("silnik pracuje");
    const OrbitElements el = computeElements(state(), ref().mu);
    const double floor = ref().radius + std::max(ref().atmosphere.height, ref().maxTerrain) + 1000.0;
    if (mode_ != MotionMode::FreeFall || !el.closed() || el.periapsis < floor || el.apoapsis > ref().soi * 0.9) return no("potrzebna stała orbita nad atmosferą i górami");
    return true;
}

// Bryła fizyki czekającego stopnia (ten sam kształt co w stosie, masa = sucha + resztka paliwa), bez tłumienia
// ruchu i bez usypiania - musi swobodnie lecieć po orbicie obok statku.
void FlightSim::createParkedBody(const Vec3& position, const Quaternion& q, const Vec3& velocity) {
    BodyDesc d;
    d.shape = stageShape(kOrbiterStage, parked_.centerOffset);
    d.position = position;
    d.orientation = q;
    d.linearVelocity = velocity;
    d.mass = static_cast<float>(vessel_.def(kOrbiterStage).dryMass + vessel_.fuel(kOrbiterStage));
    d.linearDamping = 0.0f;
    d.angularDamping = 0.02f;
    d.friction = 0.6f;
    d.restitution = 0.05f;
    d.canSleep = false;
    parked_.id = physics_.createBody(d);
}

// Rozłączenie: jedna bryła zamienia się w dwie, sprężyny rozpychają je równymi i przeciwnymi impulsami.
void FlightSim::undock() {
    std::string why;
    if (!canUndock(&why)) {
        event(FlightEventType::Warning, "Nie można rozłączyć: " + why);
        return;
    }
    if (rails_) {
        rails_ = false;
        warpIndex_ = 0;
    }
    const RigidBody old = physics_.body(ship_);
    const Vec3 base = old.position - engine3d::rotateVector(old.orientation, shipOffset_);
    const Vec3 axis = engine3d::rotateVector(old.orientation, {0.0f, 1.0f, 0.0f});
    // Przed rozłączeniem lądownik tankuje do pełna ze stopnia 2 (zostawiamy mu rezerwę) - po powrocie z poprzedniego lądowania miałby
    // pusty bak, a nowe lądowanie i start znów kosztują.
    const double need = vessel_.def(kLanderStage).fuelMass - vessel_.fuel(kLanderStage);
    const double pumped = std::clamp(std::min(need, vessel_.fuel(kOrbiterStage) - kStageReserve), 0.0, need);
    vessel_.setFuel(kLanderStage, vessel_.fuel(kLanderStage) + pumped);
    vessel_.setFuel(kOrbiterStage, vessel_.fuel(kOrbiterStage) - pumped);
    if (pumped > 20.0) event(FlightEventType::Info, "Przepompowano " + std::to_string(static_cast<int>(pumped)) + " kg paliwa do lądownika");
    physics_.destroyBody(ship_);
    vessel_.undock();
    parked_ = {};
    parked_.exists = true;
    parked_.body = refBody_;
    parked_.orientation = old.orientation;
    createParkedBody(base, old.orientation, old.linearVelocity);
    physics_.setTransform(parked_.id, base + engine3d::rotateVector(old.orientation, parked_.centerOffset), old.orientation);
    const Vec3 landerBase = base + axis * static_cast<float>(vessel_.def(kOrbiterStage).length + 0.15);
    createShip(origin_ + toDouble(landerBase), old.orientation, old.linearVelocity, {});
    const double ms = vessel_.mass(), mp = 1.0 / physics_.body(parked_.id).invMass;
    const float impulse = kUndockSpeed * static_cast<float>(1.0 / (1.0 / ms + 1.0 / mp));
    physics_.applyImpulse(ship_, axis * impulse);
    physics_.applyImpulse(parked_.id, axis * -impulse);
    event(FlightEventType::Stage, "Stopień 2 zostaje na orbicie", landerBase, 0.4f);
}

// Stan czekającego stopnia: blisko statku z bryły fizyki (względem środka bańki), daleko - z zapamiętanej orbity
// przesuniętej do chwili obecnej ruchem zaburzonym (propagatePerturbed - grawitacja wszystkich ciał).
OrbitState FlightSim::parkedState() const {
    if (physics_.valid(parked_.id)) {
        const RigidBody& b = physics_.body(parked_.id);
        return {origin_ + toDouble(b.position), frameVel_ + toDouble(b.linearVelocity)};
    }
    // Reszta (< 1 s od ostatniego advanceParked) - tym samym ruchem ze wszystkimi ciałami.
    return propagatePerturbed(system_, parked_.body, parked_.orbit, parked_.time, time_ - parked_.time);
}

// Pozycja do rysowania: przesunięta o renderLead (czas zebrany w akumulatorze, jeszcze bez kroku fizyki) - bez szarpania.
DVec3 FlightSim::parkedRenderPosition() const {
    const OrbitState st = parkedState();
    return st.r + st.v * renderLead();
}

Quaternion FlightSim::parkedOrientation() const { return physics_.valid(parked_.id) ? physics_.body(parked_.id).orientation : parked_.orientation; }

// Dane do cumowania (HUD, autopilot): oś złącza stopnia, przesunięcie dna lądownika od złącza - wzdłuż osi (gap)
// i w bok (lateral), prędkość względna, prędkość zbliżania i kąt między osiami.
DockInfo FlightSim::dockInfo() const {
    DockInfo d;
    if (!parkedHere() || !physics_.valid(ship_) || vessel_.activeStage() != kLanderStage) return d;
    const OrbitState me = state(), st = parkedState();
    const Quaternion q = parkedOrientation();
    const auto world = [](const Quaternion& r, const Vec3& v) { return toDouble(engine3d::rotateVector(r, v)); };
    d.axis = world(q, {0.0f, 1.0f, 0.0f});
    const DVec3 port = st.r - world(q, parked_.centerOffset) + d.axis * vessel_.def(kOrbiterStage).length;
    const DVec3 bottom = me.r - world(physics_.body(ship_).orientation, shipOffset_);
    d.offset = bottom - port;
    d.gap = dot(d.offset, d.axis);
    d.lateral = rejectFrom(d.offset, d.axis);
    d.distance = length(d.offset);
    d.velocity = me.v - st.v;
    d.closing = -dot(d.velocity, d.axis);
    d.angle = std::acos(std::clamp(dot(forward(), d.axis), -1.0, 1.0)) * 180.0 / kPi;
    d.valid = true;
    return d;
}

// Statek dolatuje blisko: czekający stopień dostaje znów bryłę fizyki (z wyliczonego stanu orbity).
void FlightSim::spawnParked() {
    const OrbitState st = parkedState();
    const Vec3 p = toFloat(st.r - origin_), v = toFloat(st.v - frameVel_);
    createParkedBody(p, parked_.orientation, v);
}

// Statek się oddala: zapamiętujemy orbitę, orientację i chwilę, a bryłę usuwamy - dalej stopień leci tylko "na papierze".
void FlightSim::despawnParked() {
    if (!parked_.exists || !physics_.valid(parked_.id)) return;
    parked_.orbit = parkedState();
    parked_.orientation = parkedOrientation();
    parked_.time = time_;
    physics_.destroyBody(parked_.id);
    parked_.id = kInvalidBody;
}

// Wołane w każdym kroku swobodnego lotu.
void FlightSim::updateParked() {
    if (!parkedHere() || !physics_.valid(ship_)) return;
    const double dist = length(parkedState().r - state().r);
    if (!physics_.valid(parked_.id)) {
        if (dist < kSpawnDistance) spawnParked();
        return;
    }
    if (dist > kDespawnDistance) {
        despawnParked();
        return;
    }
    RigidBody& b = physics_.body(parked_.id);
    // Pływy (bańka spada z przyspieszeniem statku, stopień jest obok) liczy pole grawitacji silnika w fixedStep.
    // Stopień sam trzyma swoje położenie (jak SAS): potrącony łagodnie wraca.
    Quaternion err = engine3d::multiply(engine3d::conjugate(b.orientation), parked_.orientation);
    if (err.w < 0.0f) err = {-err.x, -err.y, -err.z, -err.w};
    const Vec3 w = engine3d::rotateVector(engine3d::conjugate(b.orientation), b.angularVelocity);
    const auto axisTorque = [](float e, float rate, float invInertia) {
        const float want = std::clamp(2.0f * e * 0.5f, -0.05f, 0.05f);
        return std::clamp((want - rate) / (invInertia * 0.5f), -4000.0f, 4000.0f);
    };
    physics_.applyTorque(parked_.id, engine3d::rotateVector(b.orientation, {axisTorque(err.x, w.x, b.invInertiaLocal.x), axisTorque(err.y, w.y, b.invInertiaLocal.y),
                                                                            axisTorque(err.z, w.z, b.invInertiaLocal.z)}));

    const DockInfo d = dockInfo();
    if (!d.valid) return;
    if (d.distance > kArmDistance) parked_.armed = true;
    if (!parked_.armed || vessel_.legsDeployed) return;
    const double lateral = length(d.lateral);
    if (d.gap < kDockGap && d.gap > -0.5 && lateral < 0.3 && d.angle < kDockAngle && length(d.velocity) < kDockSpeed) {
        dock();
        return;
    }
    // Magnes: blisko, prawie równo i bez wyraźnego oddalania się - łagodnie ściąga na oś i domyka szczelinę. Siły równe i przeciwne.
    if (d.distance < kMagnetRange && d.gap > 0.0 && d.angle < 15.0 && d.closing > -0.10 && length(d.velocity) < 1.0) {
        const DVec3 want = d.lateral * -0.25 + d.axis * (-0.12);
        const double ms = vessel_.mass(), reduced = 1.0 / (1.0 / ms + b.invMass);
        DVec3 f = (want - d.velocity) * (reduced * 0.8);
        const double len = length(f);
        if (len > 500.0) f = f * (500.0 / len);
        physics_.applyForce(ship_, toFloat(f));
        physics_.applyForce(parked_.id, toFloat(f * -1.0));
    }
}

// Zacumowanie: dwie bryły znów są jedną, pęd zachowany.
void FlightSim::dock() {
    const RigidBody a = physics_.body(ship_), s = physics_.body(parked_.id);
    const float ma = 1.0f / a.invMass, ms = 1.0f / s.invMass;
    const Vec3 velocity = (a.linearVelocity * ma + s.linearVelocity * ms) * (1.0f / (ma + ms));
    const Vec3 base = s.position - engine3d::rotateVector(s.orientation, parked_.centerOffset);
    physics_.destroyBody(ship_);
    physics_.destroyBody(parked_.id);
    parked_ = {};
    vessel_.dock();
    controls.throttle = 0.0;
    controls.translation = {};
    controls.relative = false;
    if (controls.sas == SasMode::Dock) controls.sas = SasMode::Hold;
    nodes.clear();
    nodeLocked_ = false;
    createShip(origin_ + toDouble(base), s.orientation, velocity, {});
    event(FlightEventType::Docked, "Zacumowano - stopień 2 znów z lądownikiem", base, 0.3f);
}

// Ćwiczenie cumowania: statek (lądownik) na orbicie, a stopień 2 na tym samym okręgu, odrobinę dalej (obrót
// o kąt = odległość / promień), osią złącza w poprzek lotu.
void FlightSim::placeForDocking(int body, double altitude, double distance) {
    placeInOrbit(body, altitude, kLanderStage);
    vessel_.setFuel(kOrbiterStage, vessel_.def(kOrbiterStage).fuelMass * 0.8);
    const OrbitState s = state();
    const OrbitFrame f = orbitFrame(s);
    // Ten sam okrąg, stopień trochę dalej na orbicie - nie odpływa; oś złącza w poprzek lotu.
    const double angle = distance / length(s.r);
    const DVec3 n = f.normal;
    parked_ = {};
    parked_.exists = true;
    parked_.body = body;
    parked_.orbit = {rotateAround(s.r, n, angle), rotateAround(s.v, n, angle)};
    parked_.time = time_;
    parked_.orientation = rotationTo(normalize(f.prograde * -1.0 + f.radial * 0.15));
    parked_.armed = true;
}

} // namespace space
