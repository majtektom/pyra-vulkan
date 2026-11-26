// Krok symulacji: układy odniesienia (powierzchnia / swobodny spadek / szyny), strefy wpływu, przyspieszenie czasu.
#include "sim/flight_sim.h"

#include <algorithm>
#include <cmath>

namespace space {

using namespace engine3d::physics;

namespace {
constexpr double kSurfaceEnter = 4500.0;   // niżej (nad terenem) bańka stoi względem planety
constexpr double kSurfaceLeave = 6000.0;   // wyżej - spada swobodnie (różne progi, żeby tryb nie migotał)
constexpr float kMaxLocal = 800.0f;        // tak daleko statek może odlecieć od początku bańki przy powierzchni
} // namespace

const char* sasModeName(SasMode m) {
    switch (m) {
    case SasMode::Off: return "wył.";
    case SasMode::Hold: return "utrzymuj";
    case SasMode::Prograde: return "prograd.";
    case SasMode::Retrograde: return "retrogr.";
    case SasMode::Normal: return "normalna";
    case SasMode::AntiNormal: return "antynorm.";
    case SasMode::RadialOut: return "od planety";
    case SasMode::RadialIn: return "do planety";
    case SasMode::Maneuver: return "manewr";
    case SasMode::Target: return "cel";
    case SasMode::SurfaceUp: return "pion";
    case SasMode::Dock: return "cumowanie";
    }
    return "";
}

Quaternion rotationBetween(const Vec3& from, const Vec3& to) {
    const Vec3 a = engine3d::normalize(from), b = engine3d::normalize(to);
    const float d = engine3d::dot(a, b);
    if (d > 0.99999f) return {0.0f, 0.0f, 0.0f, 1.0f};
    if (d < -0.99999f) {   // przeciwne kierunki: pół obrotu wokół dowolnej osi prostopadłej
        const Vec3 side = std::abs(a.x) < 0.9f ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f};
        return engine3d::quaternionFromAxisAngle(engine3d::cross(a, side), engine3d::PI);
    }
    const Vec3 c = engine3d::cross(a, b);
    return engine3d::normalize(Quaternion{c.x, c.y, c.z, 1.0f + d});
}

Quaternion rotationTo(const DVec3& dir) { return rotationBetween({0.0f, 1.0f, 0.0f}, toFloat(dir)); }

FlightSim::FlightSim() {
    for (const CelestialBody& b : system_.bodies()) terrains_.push_back(std::make_shared<PlanetTerrain>(b));
    resetToPad();
}

void FlightSim::createWorld() {
    physics_ = PhysicsWorld{};
    physics_.setContactEventThreshold(1.5f);
    ship_ = kInvalidBody;
    debris_.clear();
    parked_ = {};
    pad_.clear();
    clamps_.clear();
    tiles_.clear();
    armHinge_ = -1;
    accumulator_ = 0.0;
    warpIndex_ = 0;
    warpStop_ = 0.0;
    rails_ = false;
    landed_ = destroyed_ = launched_ = false;
    restTimer_ = landTime_ = touchSpeed_ = 0.0;
    touching_ = false;
    thrust_ = dynamicPressure_ = 0.0;
    gForce_ = 1.0;
    nodeLocked_ = false;
    holdValid_ = false;
    nodes.clear();
    events_.clear();
    controls = {};
    vessel_ = Vessel{};
}

void FlightSim::resetToPad() {
    createWorld();
    time_ = 0.0;
    refBody_ = kHome;
    mode_ = MotionMode::Surface;
    frameVel_ = {};
    const DVec3 dir = terrain(kHome).launchDir();
    origin_ = dir * (ref().radius + padTopHeight());
    physics_.setGravity(toFloat(dir * -ref().surfaceGravity()));
    createPad();
    createShip(origin_, rotationTo(dir), {}, {});
    createClamps();
    updateTerrainColliders();
    landed_ = true;
    controls.sas = SasMode::Hold;
}

void FlightSim::placeInOrbit(int body, double altitude, int activeStage, double inclination) {
    createWorld();
    refBody_ = body;
    while (vessel_.activeStage() < activeStage) vessel_.dropStage();
    const double r = ref().radius + altitude;
    const DVec3 pos{r, 0.0, 0.0};
    // Zgodnie z obiegiem planet (normalna +Y), obrócone wokół promienia o nachylenie (start na równiku = w węźle orbity).
    const DVec3 vel = rotateAround(DVec3{0.0, 0.0, -std::sqrt(ref().mu / r)}, DVec3{-1.0, 0.0, 0.0}, inclination);
    mode_ = MotionMode::FreeFall;
    physics_.setGravity({});
    origin_ = pos;
    frameVel_ = vel;
    launched_ = true;
    createShip(pos, rotationTo(normalize(vel)), {}, {});
}

void FlightSim::placeAbove(int body, const DVec3& dir, double height, const DVec3& velocity, int activeStage) {
    createWorld();
    refBody_ = body;
    while (vessel_.activeStage() < activeStage) vessel_.dropStage();
    const DVec3 d = normalize(dir);
    origin_ = d * (ref().radius + terrain(body).height(d) + height);
    mode_ = MotionMode::Surface;
    frameVel_ = {};
    physics_.setGravity(toFloat(d * (-ref().mu / lengthSq(origin_))));
    launched_ = true;
    createShip(origin_, rotationTo(d), toFloat(velocity), {});
    updateTerrainColliders();
}

// --- Stan ---

OrbitState FlightSim::state() const {
    if (!physics_.valid(ship_)) return {origin_, frameVel_};
    const RigidBody& b = physics_.body(ship_);
    return {origin_ + toDouble(b.position), frameVel_ + toDouble(b.linearVelocity)};
}

DVec3 FlightSim::up() const { return normalize(state().r); }
double FlightSim::altitude() const { return length(state().r) - ref().radius; }
double FlightSim::groundHeight() const { return terrain(refBody_).height(up()); }

double FlightSim::heightAboveGround() const {
    if (!physics_.valid(ship_)) return altitude() - groundHeight();
    // Dół statku wzdłuż pionu: środek masy minus rzut przesunięcia (ze stopkami nóg).
    const double tilt = std::abs(dot(forward(), up()));
    const double legs = vessel_.legsDeployed ? 0.9 : 0.0;
    return altitude() - groundHeight() - (shipOffset_.y + legs) * tilt - vessel_.def(vessel_.activeStage()).radius * (1.0 - tilt);
}

double FlightSim::verticalSpeed() const { return dot(state().v, up()); }
double FlightSim::horizontalSpeed() const { return length(rejectFrom(state().v, up())); }

DVec3 FlightSim::forward() const {
    if (!physics_.valid(ship_)) return up();
    return toDouble(engine3d::rotateVector(physics_.body(ship_).orientation, {0.0f, 1.0f, 0.0f}));
}

double FlightSim::pressure() const { return ref().pressure(altitude()); }

std::vector<TrajectorySegment> FlightSim::predict(bool withNodes, int maxSegments) const {
    static const std::vector<ManeuverNode> none;
    return TrajectoryPredictor(system_).predict(state(), refBody_, time_, withNodes ? nodes : none, maxSegments);
}

// --- Węzły manewru ---

double FlightSim::nodeBurnStart() const {
    if (nodes.empty()) return 0.0;
    return nodes.front().time - 0.5 * vessel_.burnTime(length(nodes.front().dv));
}

DVec3 FlightSim::nodeRemaining() const {
    if (nodes.empty()) return {};
    if (nodeLocked_) return nodeRemaining_;
    const OrbitState s = propagate(state(), ref().mu, nodes.front().time - time_);
    return nodeDeltaV(nodes.front(), s);
}

// --- Czas ---

const std::vector<double>& FlightSim::warpRates() {
    static const std::vector<double> rates{1.0, 2.0, 4.0, 10.0, 50.0, 200.0, 1000.0, 5000.0, 20000.0, 100000.0};
    return rates;
}

bool FlightSim::canUseRails(std::string* why) const {
    auto no = [&](const char* text) {
        if (why) *why = text;
        return false;
    };
    if (destroyed_) return no("statek zniszczony");
    if (landed_) return true;
    if (thrust_ > 0.0 || controls.throttle > 0.0) return no("silnik pracuje");
    if (length(controls.translation) > 0.0f) return no("silniczki manewrowe pracują");
    if (mode_ == MotionMode::Surface) return no("za blisko powierzchni");
    if (altitude() < ref().atmosphere.height) return no("statek w atmosferze");
    if (altitude() < ref().maxTerrain + 1500.0) return no("za nisko nad górami");
    return true;
}

void FlightSim::setWarpIndex(int i) {
    i = std::clamp(i, 0, static_cast<int>(warpRates().size()) - 1);
    if (warpRates()[static_cast<size_t>(i)] > 4.0) {
        std::string why;
        if (!canUseRails(&why)) {
            event(FlightEventType::Warning, "Nie można przyspieszyć czasu: " + why);
            i = std::min(i, 2);
        }
    }
    warpIndex_ = i;
    if (warp() <= 4.0) warpStop_ = 0.0;
}

void FlightSim::update(double dt) {
    // Automatyczne przyspieszenie do zadanej chwili: największy mnożnik, przy którym nie przeskoczymy celu w 1,5 s.
    if (warpStop_ > 0.0) {
        const double left = warpStop_ - time_;
        if (left <= 0.0) {
            warpStop_ = 0.0;
            warpIndex_ = 0;
        } else {
            int best = 0;
            const bool rails = canUseRails();
            for (int i = 0; i < static_cast<int>(warpRates().size()); ++i) {
                const double rate = warpRates()[static_cast<size_t>(i)];
                if ((rate <= 4.0 || rails) && rate * 1.5 <= left) best = i;
            }
            warpIndex_ = best;
        }
    }
    if (warp() > 4.0 && !canUseRails()) warpIndex_ = 0;
    const bool wantRails = warp() > 4.0;
    if (wantRails != rails_) {
        rails_ = wantRails;
        if (rails_) {
            clearDebris();
            despawnParked();
            if (!landed_) computeRailsLimits();
        }
    }
    if (rails_) {
        advanceRails(std::min(dt, 0.1) * warp());
        return;
    }
    accumulator_ += std::min(dt, 0.1) * warp();
    int guard = 0;
    while (accumulator_ >= kFixed && guard++ < 40) {
        fixedStep();
        accumulator_ -= kFixed;
    }
    if (guard >= 40) accumulator_ = 0.0;
}

// --- Stały krok fizyki ---

void FlightSim::fixedStep() {
    if (physics_.valid(ship_)) {
        applyForces(kFixed);
        applyAttitude();
    }
    const OrbitState before = state();
    if (mode_ == MotionMode::Surface) {
        // Grawitacja w miejscu statku: kierunek i wartość zmieniają się wolno, w bańce wystarcza jeden wektor.
        physics_.setGravity(toFloat(normalize(before.r) * (-ref().mu / lengthSq(before.r))));
        physics_.step(PhysicsWorld::kFixedStep);
    } else {
        physics_.step(PhysicsWorld::kFixedStep);
        // Bańka spada po swojej orbicie; zmianę prędkości statku (ciąg) przejmuje zaraz potem.
        const OrbitState o = propagate({origin_, frameVel_}, ref().mu, kFixed);
        origin_ = o.r;
        frameVel_ = o.v;
    }
    time_ += kFixed;
    // Przeciążenie: przyspieszenie poza grawitacją (to, co czuje załoga).
    if (physics_.valid(ship_)) {
        const OrbitState after = state();
        const DVec3 grav = normalize(before.r) * (-ref().mu / lengthSq(before.r));
        const double g = length((after.v - before.v) / kFixed - grav) / kG0;
        gForce_ += (g - gForce_) * 0.15;
    }
    processContacts();
    if (physics_.valid(ship_)) checkImpact(before);
    updateDebris(kFixed);
    if (!physics_.valid(ship_)) return;

    const double hag = altitude() - groundHeight();
    if (mode_ == MotionMode::Surface) {
        const RigidBody& b = physics_.body(ship_);
        if (length(b.position) > kMaxLocal) shiftOrigin(b.position);
        updateTerrainColliders();
        if (hag > kSurfaceLeave) enterFreeFall();
    } else {
        recenterFreeFall();
        updateParked();
        if (hag < kSurfaceEnter) enterSurface();
        else checkSoi();
    }
}

// --- Układy odniesienia ---

void FlightSim::shiftOrigin(const Vec3& d) {
    origin_ += toDouble(d);
    const auto& bodies = physics_.bodies();
    for (int i = 0; i < static_cast<int>(bodies.size()); ++i) {
        if (bodies[static_cast<size_t>(i)].alive && bodies[static_cast<size_t>(i)].type == BodyType::Dynamic) {
            physics_.setTransform(i, bodies[static_cast<size_t>(i)].position - d, bodies[static_cast<size_t>(i)].orientation);
        }
    }
    // Ciała nieruchome liczymy z położeń w double - bez narastania błędów zaokrągleń.
    for (auto& [key, t] : tiles_) physics_.setTransform(t.id, toFloat(t.position - origin_), {0.0f, 0.0f, 0.0f, 1.0f});
    for (PadBody& p : pad_) {
        if (!p.arm) physics_.setTransform(p.id, toFloat(p.position - origin_), physics_.body(p.id).orientation);
    }
}

// Swobodny spadek: po każdym kroku początek bańki wraca na statek i przejmuje jego prędkość - liczby w fizyce są małe.
void FlightSim::recenterFreeFall() {
    const Vec3 dp = physics_.body(ship_).position, dv = physics_.body(ship_).linearVelocity;
    origin_ += toDouble(dp);
    frameVel_ += toDouble(dv);
    const auto& bodies = physics_.bodies();
    for (int i = 0; i < static_cast<int>(bodies.size()); ++i) {
        if (!bodies[static_cast<size_t>(i)].alive) continue;
        physics_.setTransform(i, bodies[static_cast<size_t>(i)].position - dp, bodies[static_cast<size_t>(i)].orientation);
        physics_.body(i).linearVelocity -= dv;
    }
}

void FlightSim::enterFreeFall() {
    clearTerrainColliders();
    destroyPad();
    mode_ = MotionMode::FreeFall;
    physics_.setGravity({});
    recenterFreeFall();
}

void FlightSim::enterSurface() {
    despawnParked();
    mode_ = MotionMode::Surface;
    const Vec3 v = toFloat(frameVel_);
    for (int i = 0; i < static_cast<int>(physics_.bodies().size()); ++i) {
        if (physics_.valid(i) && physics_.body(i).isDynamic()) physics_.body(i).linearVelocity += v;
    }
    frameVel_ = {};
    const DVec3 pos = state().r;
    physics_.setGravity(toFloat(normalize(pos) * (-ref().mu / lengthSq(pos))));
    if (refBody_ == kHome && length(pos - terrain(kHome).launchDir() * ref().radius) < 20000.0) createPad();
}

// --- Strefy wpływu ---

void FlightSim::setRefBody(int body, const OrbitState& s) {
    // Przesunięcie bańki o stały wektor: lokalne położenia i prędkości ciał się nie zmieniają.
    despawnParked();
    const OrbitState old = state();
    origin_ += s.r - old.r;
    frameVel_ += s.v - old.v;
    refBody_ = body;
    nodeLocked_ = false;
    event(FlightEventType::SoiChange, "Strefa wpływu: " + ref().name);
}

void FlightSim::checkSoi() {
    const OrbitState s = state();
    if (ref().parent >= 0 && length(s.r) > ref().soi) {
        const int p = ref().parent;
        setRefBody(p, system_.convert(s, refBody_, p, time_));
        return;
    }
    for (int i = 0; i < system_.count(); ++i) {
        if (system_.body(i).parent != refBody_) continue;
        if (length(s.r - system_.relativeState(i, time_).r) < system_.body(i).soi * 0.9999) {
            setRefBody(i, system_.convert(s, refBody_, i, time_));
            return;
        }
    }
}

// --- Przyspieszenie czasu na szynach ---

// Liczone raz po wejściu na szyny i po każdym zdarzeniu: kiedy zmieni się strefa, a kiedy trzeba zwolnić.
void FlightSim::computeRailsLimits() {
    const OrbitState s = state();
    const TrajectorySegment seg = TrajectoryPredictor(system_).nextEvent(s, refBody_, time_, time_ + 4.0e5);
    railsEvent_ = seg.end;
    railsEventTime_ = seg.end == SegmentEnd::None ? 1e300 : seg.tEnd;
    railsNextBody_ = seg.nextBody;
    railsStopTime_ = 1e300;
    const double floorAlt = std::max(ref().atmosphere.height, ref().maxTerrain + 1500.0) + 200.0;
    const double dt = timeToRadius(s, ref().mu, ref().radius + floorAlt, false);
    if (dt >= 0.0) railsStopTime_ = time_ + dt;
    if (!nodes.empty() && nodes.front().time > time_) railsStopTime_ = std::min(railsStopTime_, nodeBurnStart() - 20.0);
    if (seg.end == SegmentEnd::None) railsEventTime_ = seg.tEnd;   // po pełnym obiegu sprawdzamy od nowa (ciała się przesunęły)
}

void FlightSim::advanceRails(double dt) {
    if (landed_) {
        time_ += dt;
        return;
    }
    if (!nodes.empty()) railsStopTime_ = std::min(railsStopTime_, std::max(time_, nodeBurnStart() - 20.0));
    for (int i = 0; i < 16 && dt > 0.0; ++i) {
        const double tNext = std::min({time_ + dt, railsEventTime_, railsStopTime_});
        const double step = std::max(0.0, tNext - time_);
        const OrbitState o = propagate({origin_, frameVel_}, ref().mu, step);
        origin_ = o.r;
        frameVel_ = o.v;
        time_ += step;
        dt -= step;
        if (time_ >= railsStopTime_) {
            warpIndex_ = 0;
            warpStop_ = 0.0;
            rails_ = false;
            return;
        }
        if (time_ >= railsEventTime_) {
            if (railsEvent_ == SegmentEnd::SoiEnter || railsEvent_ == SegmentEnd::SoiExit) {
                setRefBody(railsNextBody_, system_.convert(state(), refBody_, railsNextBody_, time_));
                // Wejście w nową strefę to dobry moment na poprawkę kursu - zwalniamy (chyba że trwa lot "do chwili").
                if (warpStop_ <= 0.0) warpIndex_ = std::min(warpIndex_, 4);
            }
            computeRailsLimits();
            if (railsEventTime_ <= time_) railsEventTime_ = time_ + 1.0;
        }
    }
}

// --- Zdarzenia ---

void FlightSim::event(FlightEventType t, const std::string& text, float strength) {
    const Vec3 p = physics_.valid(ship_) ? physics_.body(ship_).position : Vec3{};
    events_.push_back({t, text, p, strength});
}

void FlightSim::event(FlightEventType t, const std::string& text, const Vec3& pos, float strength) { events_.push_back({t, text, pos, strength}); }

} // namespace space
