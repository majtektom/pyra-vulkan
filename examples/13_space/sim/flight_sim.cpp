// Krok symulacji: układy odniesienia (powierzchnia / swobodny spadek / szyny), strefy wpływu, przyspieszenie czasu.
#include "sim/flight_sim.h"

#include "sim/gravity.h"

#include <algorithm>
#include <cmath>

namespace space {

using namespace engine3d::physics;

namespace {
constexpr double kSurfaceEnter = 4500.0;   // niżej (nad terenem) bańka stoi względem planety
constexpr double kSurfaceLeave = 6000.0;   // wyżej - spada swobodnie (różne progi, żeby tryb nie migotał)
constexpr float kMaxLocal = 800.0f;        // tak daleko statek może odlecieć od początku bańki przy powierzchni
} // namespace

// Krótka nazwa trybu stabilizacji (SAS) na HUD.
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

// Teren każdego ciała (wspólny dla fizyki i grafiki) i statek na wyrzutni.
FlightSim::FlightSim() {
    for (const CelestialBody& b : system_.bodies()) terrains_.push_back(std::make_shared<PlanetTerrain>(b));
    resetToPad();
}

// Nowy, pusty świat fizyki i wyzerowany stan lotu (szczątki, wyrzutnia, kafle kolizji, przyspieszenie, nagrzewanie...).
void FlightSim::createWorld() {
    nodeCacheValid_ = false;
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
    heat_ = {};
    heatWarned_ = shieldWarned_ = false;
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
    if (!withNodes || nodes.empty() || !nodeLocked_) return TrajectoryPredictor(system_, true).predict(state(), refBody_, time_, withNodes ? nodes : none, maxSegments);
    // W trakcie zapłonu: to, co już spalone, jest w obecnym stanie, więc pierwszy węzeł zastępuje RESZTA zapłonu - w chwili węzła,
    // a gdy ta minęła (druga połowa zapłonu), od razu. Inaczej prognoza (i miejsce kolejnych manewrów zaplanowanych w trakcie)
    // liczyłaby cały zapłon jeszcze raz albo, po chwili węzła, pomijała go wcale.
    std::vector<ManeuverNode> plan = nodes;
    const OrbitFrame f = orbitFrame(state());
    plan.front() = {std::max(time_, nodes.front().time), {dot(nodeRemaining_, f.prograde), dot(nodeRemaining_, f.normal), dot(nodeRemaining_, f.radial)}};
    return TrajectoryPredictor(system_, true).predict(state(), refBody_, time_, plan, maxSegments);
}

OrbitState FlightSim::coast(const OrbitState& s, double t, double dt) const { return propagatePerturbed(system_, refBody_, s, t, dt); }

// --- Węzły manewru ---

double FlightSim::nodeBurnStart() const {
    if (nodes.empty()) return 0.0;
    return nodes.front().time - 0.5 * vessel_.burnTime(length(nodes.front().dv));
}

DVec3 FlightSim::nodeRemaining() const {
    if (nodes.empty()) return {};
    if (nodeLocked_) return nodeRemaining_;
    return nodeDeltaV(nodes.front(), nodeState());
}

OrbitState FlightSim::nodeState() const {
    if (nodes.empty()) return state();
    const double t = nodes.front().time;
    // Przy ziemi i w trakcie zapłonu liczymy od nowa (węzeł jest wtedy blisko - to tanie).
    const bool steady = mode_ == MotionMode::FreeFall && thrust_ <= 0.0 && controls.throttle <= 0.0 && length(controls.translation) <= 0.0f;
    if (steady && nodeCacheValid_ && nodeCacheTime_ == t && nodeCacheBody_ == refBody_) return nodeCacheState_;
    const OrbitState s = t > time_ ? coast(state(), time_, t - time_) : state();
    nodeCacheState_ = s;
    nodeCacheTime_ = t;
    nodeCacheBody_ = refBody_;
    nodeCacheValid_ = steady;
    return s;
}

// --- Czas ---

const std::vector<double>& FlightSim::warpRates() {
    static const std::vector<double> rates{1.0, 2.0, 4.0, 10.0, 50.0, 200.0, 1000.0, 5000.0, 20000.0, 100000.0};
    return rates;
}

// Czy wolno włączyć przyspieszenie czasu "na szynach" (sam ruch po orbicie, bez fizyki): silniki wyłączone,
// statek nad atmosferą i górami, tor nie schodzi w atmosferę. Na ziemi - zawsze. Powód odmowy trafia do why.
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
    // Tuż nad progiem i w dół: szyny i tak zatrzymałyby się od razu (FlightSim::advanceRailsPerturbed) - bez tego włączały się
    // i wyłączały w każdej klatce, a czas stał.
    if (altitude() < railsFloor() + 50.0 && verticalSpeed() < 0.0) return no("tor schodzi w atmosferę");
    return true;
}

// Ustawia mnożnik czasu. Powyżej x4 potrzebne są szyny - gdy nie wolno, zostajemy na x4 (fizyka) i ostrzegamy.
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
        if (physics_.valid(ship_)) applyAttitude();   // przegrzanie w applyForces może zniszczyć statek
    }
    const OrbitState before = state();
    // Grawitacja w miejscu statku (z przyciąganiem pozostałych ciał, gdy model to Encke).
    const DVec3 grav = gravityAcceleration(system_, refBody_, before.r, time_);
    if (mode_ == MotionMode::Surface) {
        // Kierunek i wartość zmieniają się wolno, w bańce wystarcza jeden wektor.
        physics_.setGravity(toFloat(grav));
        physics_.step(PhysicsWorld::kFixedStep);
    } else {
        // Pływy: bańka spada razem ze statkiem (po kroku wraca na niego - recenterFreeFall), a ciała obok (odłamki, zaparkowany
        // stopień) są w innym miejscu pola - każde dostaje różnicę grawitacji względem statku, żeby leciało po własnej orbicie
        // (ta sama grawitacja co ruch bańki, gravity.h). Statek dostaje wtedy zero - jego tor liczy ruch bańki.
        // Pole ustawiamy tylko na czas kroku: przechwytuje `this`, a kopia FlightSim (szybki zapis) nie może go zabrać.
        const DVec3 shipPos = origin_ + toDouble(physics_.valid(ship_) ? physics_.body(ship_).position : Vec3{});
        const DVec3 gShip = gravityAcceleration(system_, refBody_, shipPos, time_);
        physics_.setGravityField([this, gShip](const Vec3& p) {
            return toFloat(gravityAcceleration(system_, refBody_, origin_ + toDouble(p), time_) - gShip);
        });
        physics_.step(PhysicsWorld::kFixedStep);
        physics_.setGravityField({});
        // Bańka spada po swojej orbicie (stożkowa + zaburzenia, gravity.h); zmianę prędkości statku (ciąg) przejmuje zaraz potem.
        const OrbitState o = propagatePerturbed(system_, refBody_, {origin_, frameVel_}, time_, kFixed);
        origin_ = o.r;
        frameVel_ = o.v;
    }
    time_ += kFixed;
    advanceParked();
    // Przeciążenie: przyspieszenie poza grawitacją (to, co czuje załoga).
    if (physics_.valid(ship_)) {
        const OrbitState after = state();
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
    physics_.shiftOrigin(d);   // silnik przesuwa wszystkie ciała, drzewo AABB i pamięć kontaktów
    // Ciała nieruchome ustawiamy jeszcze raz z położeń w double - bez narastania błędów zaokrągleń.
    for (auto& [key, t] : tiles_) physics_.setTransform(t.id, toFloat(t.position - origin_), {0.0f, 0.0f, 0.0f, 1.0f});
    for (PadBody& p : pad_) {
        if (!p.arm) physics_.setTransform(p.id, toFloat(p.position - origin_), physics_.body(p.id).orientation);
    }
}

// Swobodny spadek: po każdym kroku początek bańki wraca na statek i przejmuje jego prędkość - liczby w fizyce są małe.
void FlightSim::recenterFreeFall() {
    const Vec3 dp = physics_.body(ship_).position, dv = physics_.body(ship_).linearVelocity;
    // Każda zmiana prędkości poza grawitacją (ciąg, odrzucenie stopnia, zderzenie, opór) zmienia przyszły tor - nodeState od nowa.
    if (engine3d::lengthSq(dv) > 1e-12f) nodeCacheValid_ = false;
    origin_ += toDouble(dp);
    frameVel_ += toDouble(dv);
    physics_.shiftOrigin(dp, dv);   // nowy początek i układ odniesienia: statek w (0,0,0) i w spoczynku
}

// Przejście w swobodny lot: bez kolizji z terenem i wyrzutni, grawitacja silnika fizyki = 0, bo cała bańka
// spada razem ze statkiem po orbicie (w jej układzie nic nie "ciąży").
void FlightSim::enterFreeFall() {
    clearTerrainColliders();
    destroyPad();
    mode_ = MotionMode::FreeFall;
    physics_.setGravity({});
    recenterFreeFall();
}

// Przejście w lot przy powierzchni: prędkość bańki przechodzi na ciała (układ bańki przestaje się ruszać),
// fizyka dostaje zwykłą grawitację w dół; przy wyrzutni Modrej odtwarzamy wyrzutnię.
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

// Zmiana strefy wpływu: wyjście poza sferę obecnego ciała - do rodzica; wejście w sferę jednego z jego dzieci
// (księżyca) - do niego. Stan statku przeliczamy do nowego układu odniesienia.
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

// Liczone raz po wejściu na szyny: do kiedy wolno przyspieszać (przed zapłonem). Strefę wpływu i wysokość sprawdza każdy
// krok (advanceRailsPerturbed), więc tutaj zostaje tylko węzeł manewru.
void FlightSim::computeRailsLimits() {
    railsStopTime_ = 1e300;
    if (!nodes.empty() && nodes.front().time > time_) railsStopTime_ = std::min(railsStopTime_, nodeBurnStart() - 20.0);
}

// Krok na szynach: grzanie tylko stygnie; na ziemi płynie sam czas; w locie ruch po orbicie zaburzonej
// i czekający stopień, z zatrzymaniem 20 s przed zapłonem.
void FlightSim::advanceRails(double dt) {
    // Na szynach (poza atmosferą) poszycie tylko stygnie - promieniowaniem, jak w zwykłym locie.
    heat_ = stepHeat(heat_, 0.0, 0.0, 1.0, 0.0, dt);
    if (landed_) {
        time_ += dt;
        return;
    }
    // Węzeł dodany już na szynach: zwolnij 20 s przed zapłonem.
    if (!nodes.empty()) railsStopTime_ = std::min(railsStopTime_, std::max(time_, nodeBurnStart() - 20.0));
    advanceRailsPerturbed(dt);
    advanceParked();
}

// Najniższa wysokość lotu na szynach: nad atmosferą i z zapasem nad najwyższymi górami.
double FlightSim::railsFloor() const { return std::max(ref().atmosphere.height, ref().maxTerrain + 1500.0) + 200.0; }

// Wyłącza przyspieszenie czasu (powrót do x1, bez szyn).
void FlightSim::stopRails() {
    warpIndex_ = 0;
    warpStop_ = 0.0;
    rails_ = false;
}

// Szyny z zaburzeniami: kroki Encke'a (długie - stożkową liczy wzór, całkujemy tylko odchyłkę). Strefę wpływu i wysokość
// sprawdzamy po każdym kroku; zmiana strefy zmienia tylko układ odniesienia, nie ruch, więc nie trzeba trafiać w nią co do
// sekundy. Zejście pod próg szyn - chwila doprecyzowana bisekcją, potem zwykły lot.
void FlightSim::advanceRailsPerturbed(double dt) {
    for (int i = 0; i < 40000 && dt > 0.0; ++i) {
        const OrbitState s{origin_, frameVel_};
        const double floorR = ref().radius + railsFloor();
        double h = std::min({enckeStepSize(system_, refBody_, s, time_), dt, std::max(0.0, railsStopTime_ - time_)});
        OrbitState n = enckeStep(system_, refBody_, s, time_, h);
        // Zatrzymujemy tylko przy opadaniu pod próg (wznoszący się tuż nad atmosferą statek może lecieć dalej - jak w wersji stożkowej).
        const auto falling = [&](const OrbitState& x) { return length(x.r) < floorR && dot(x.r, x.v) < 0.0; };
        const bool low = falling(n);
        if (low) {
            double lo = 0.0, hi = h;
            for (int k = 0; k < 40; ++k) {
                const double mid = 0.5 * (lo + hi);
                (falling(enckeStep(system_, refBody_, s, time_, mid)) ? hi : lo) = mid;
            }
            h = lo;
            n = enckeStep(system_, refBody_, s, time_, h);
        }
        origin_ = n.r;
        frameVel_ = n.v;
        time_ += h;
        dt -= h;
        if (low || time_ >= railsStopTime_) {
            stopRails();
            return;
        }
        const int before = refBody_;
        checkSoi();
        if (refBody_ != before) {
            // Wejście w nową strefę to dobry moment na poprawkę kursu - zwalniamy (chyba że trwa lot "do chwili").
            if (warpStop_ <= 0.0) warpIndex_ = std::min(warpIndex_, 4);
            computeRailsLimits();
        }
    }
}

// Zaparkowany stopień (z daleka) leci tym samym modelem grawitacji co statek - inaczej po godzinach w strefie Perły oba
// rozjechałyby się o kilometry i spotkanie zaplanowane z jego orbity by chybiało. Doganiamy go co sekundę gry,
// resztę dolicza wzór Keplera w parkedState().
void FlightSim::advanceParked() {
    if (!parked_.exists || physics_.valid(parked_.id) || time_ - parked_.time < 1.0) return;
    parked_.orbit = propagatePerturbed(system_, parked_.body, parked_.orbit, parked_.time, time_ - parked_.time);
    parked_.time = time_;
}

// --- Zdarzenia ---

void FlightSim::event(FlightEventType t, const std::string& text, float strength) {
    const Vec3 p = physics_.valid(ship_) ? physics_.body(ship_).position : Vec3{};
    events_.push_back({t, text, p, strength});
}

void FlightSim::event(FlightEventType t, const std::string& text, const Vec3& pos, float strength) { events_.push_back({t, text, pos, strength}); }

} // namespace space
